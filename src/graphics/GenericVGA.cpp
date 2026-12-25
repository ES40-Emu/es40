/* ES40 emulator.
 * Copyright (C) 2026 ES40 Emulator contributors
 *
 * WWW    : https://github.com/ES40-Emu/es40
 *
 * SPDX-License-Identifier: BSD-1-Clause
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS AND CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#include "StdAfx.h"
#include "GenericVGA.h"
#include "system/System.h"

#include <chrono>
#include <cmath>
#include <mutex>

namespace {
enum { LegacyIO = 1, LegacyMemory = 4, DispiProbe = 6, BiosPort = 7 };
constexpr u32 vga_io_base = 0x3b0;
constexpr u32 vram_size = 1024 * 1024;
}

CGenericVGA::CGenericVGA(CConfigurator* cfg, CSystem* system, int bus, int device,
	bx_gui_c& display)
	: vga_device(cfg, system, bus, device), CDisplayOutputProvider(0, display, cfg)
{
	pci_state = {};
}

CGenericVGA::~CGenericVGA()
{
	m_stop = true;
	m_thread.join();
}

void CGenericVGA::init()
{
	if (vga.memory)
		return;

	const char* path = myCfg->get_text_value("rom", "vgabios.bin");
	FILE* rom = fopen(path, "rb");
	if (!rom)
		FAILURE_1(FileNotFound, "VGA ROM file %s not found", path);
	const size_t bytes = fread(m_rom, 1, sizeof(m_rom), rom);
	const bool invalid = !bytes || fgetc(rom) != EOF || ferror(rom);
	fclose(rom);
	if (invalid)
		FAILURE_1(Configuration, "Cannot read VGA ROM %s (expected 1 to 65536 bytes)", path);

	m_vram = std::make_unique<u8[]>(vram_size);
	vga.memory = m_vram.get();
	set_vram_size(vram_size);
	init_maps();
	// VGABIOS 0.9d keeps video enabled (bit 5) during palette transfers.
	m_atc_map.global_mask(0x1f);
	m_3cx_map(3, 3).lrw8(
		NAME([this](offs_t) { return vga.oak.reg; }),
		NAME([this](offs_t, u8 data) { vga.oak.reg = data; }));
	device_start();
	save_item(NAME(vga.crtc.horz_blank_end));
	save_item(NAME(vga.cursor.visible));
	save_item(NAME(vga.oak.reg));

	add_legacy_io(LegacyIO, vga_io_base, 0x30);
	add_legacy_mem(LegacyMemory, 0xa0000, 0x20000);
	// No VBE. SRM splits the probe word at 0x1cf across 0x1cf and 0x1d0.
	add_legacy_io(DispiProbe, 0x1ce, 3);
	add_legacy_io(BiosPort, 0x500, 1);

	u32 data[64]{}, mask[64]{};
	data[0x00 / 4] = 0x11111234; // Match the PCIR record in the standard VGABIOS image.
	data[0x08 / 4] = 0x03000000;
	data[0x30 / 4] = 0x000c0000;
	data[0x3c / 4] = 0xff;
	mask[0x04 / 4] = 3;
	mask[0x0c / 4] = 0xffff;
	mask[0x30 / 4] = 0xffff0001;
	mask[0x3c / 4] = 0xff;
	add_function(0, data, mask);
	ResetPCI();
	printf("%s: Generic PCI VGA, %u KiB video RAM\n", devid_string, vram_size / 1024);
}

void CGenericVGA::ResetPCI()
{
	CPCIDevice::ResetPCI();
	zero();
	device_reset();
	vga.crtc.maximum_scan_line = 1;
	vga.crtc.vert_disp_end = 399;
	vga.dac.dirty = 1;
	vga.gc.bit_mask = 0xff;
	vga.sequencer.data[0] = 3;
	vga.sequencer.data[4] = 6;
	vga.sequencer.char_sel.base[0] = vga.sequencer.char_sel.base[1] = 0x20000;
	vga.attribute.state = 1;
	m_length = 0;
	recompute_params();
}

u32 CGenericVGA::ReadMem_Bar(int func, int bar, u32 address, int dsize)
{
	if (func != 0 || bar != 6)
		return 0xffffffff;
	u32 data = 0;
	for (int i = 0; i < dsize / 8 && i < 4 && u64(address) + i < sizeof(m_rom); ++i)
		data |= u32(m_rom[address + i]) << (8 * i);
	return data;
}

bool CGenericVGA::decodes_memory_access(int index, u64 address, int dsize,
	bool write) const noexcept
{
	if (index >= PCI_RANGE_BASE)
		return CPCIDevice::decodes_memory_access(index, address, dsize, write);

	const u32 command = endian_32(pci_state.config_data[0][1]);
	if (index == LegacyMemory)
	{
		if (!(command & 2) || address >= 0x20000)
			return false;
		const u64 end = address + dsize / 8;
		switch (vga.gc.memory_map_sel)
		{
		case 0: return end <= 0x20000;
		case 1: return end <= 0x10000;
		case 2: return address >= 0x10000 && end <= 0x18000;
		default: return address >= 0x18000 && end <= 0x20000;
		}
	}
	if (!(command & 1))
		return false;
	if (index == BiosPort)
		return write && address == 0 && dsize == 8;
	if (index == DispiProbe)
		return (dsize == 8 && address < 3) || (dsize == 16 && address < 2);
	if (index != LegacyIO || address >= 0x30)
		return false;

	const u32 port = vga_io_base + u32(address);
	const u32 crtc = m_ioas ? 0x3d0 : 0x3b0;
	return (port >= 0x3c0 && port <= 0x3cf) ||
		port == crtc + 4 || port == crtc + 5 || port == crtc + 0xa;
}

u32 CGenericVGA::ReadMem_Legacy(int index, u32 address, int dsize)
{
	if (index == DispiProbe || !decodes_memory_access(index, address, dsize, false))
		return dsize == 8 ? 0xff : dsize == 16 ? 0xffff : 0xffffffff;

	u32 data = 0;
	for (int i = 0; i < dsize / 8 && i < 4; ++i)
	{
		u8 value = 0xff;
		const u32 port = vga_io_base + address + i;
		if (index == LegacyMemory)
			value = mem_r(address + i);
		else if (port == 0x3ba || port == 0x3da)
			value = input_status();
		else
			vga_io_read(port, value);
		data |= u32(value) << (8 * i);
	}
	return data;
}

void CGenericVGA::WriteMem_Legacy(int index, u32 address, int dsize, u32 data)
{
	if (index == DispiProbe || !decodes_memory_access(index, address, dsize, true))
		return;
	if (index == BiosPort)
	{
		bios_message(u8(data));
		return;
	}
	for (int i = 0; i < dsize / 8 && i < 4; ++i, data >>= 8)
	{
		if (index == LegacyMemory)
			mem_w(address + i, u8(data));
		else
			vga_io_write(vga_io_base + address + i, u8(data));
	}
}

void CGenericVGA::bios_message(u8 byte)
{
	if (byte == '\t' || (byte >= 0x20 && byte <= 0x7e))
		m_line[m_length++] = char(byte);
	if (m_length && (byte == '\r' || byte == '\n' || m_length == sizeof(m_line)))
	{
		printf("%s: VGABIOS: %.*s\n", devid_string, int(m_length), m_line);
		fflush(stdout);
		m_length = 0;
	}
}

void CGenericVGA::recompute_params()
{
	recompute_params_clock(1, BIT(vga.miscellaneous_output, 2) ? 28'636'363 : 25'174'800);
}

unsigned CGenericVGA::character_width() const
{
	return vga.gc.alpha_dis || BIT(vga.sequencer.data[1], 0) ? 8 : 9;
}

u8 CGenericVGA::input_status()
{
	vga.attribute.state = 0;
	const auto& crtc = vga.crtc;
	if (!crtc.sync_en)
		return 0x04;

	// The ES40 screen shim leaves retrace timing to the card.
	const unsigned columns = crtc.horz_total + 5;
	const unsigned lines = crtc.vert_total + 2;
	const std::chrono::duration<double> now = cSystem->device_access_time().time_since_epoch();
	const unsigned pos = unsigned(std::fmod(now.count() * screen().pixel_clock_hz / character_width(),
		double(columns * lines)));
	const unsigned line = pos / columns;
	const unsigned length = ((crtc.vert_retrace_end - crtc.vert_retrace_start - 1) & 15) + 1;
	const bool retrace = crtc.vert_retrace_start < lines &&
		(line + lines - crtc.vert_retrace_start) % lines < length;
	const bool blank = retrace || line > crtc.vert_disp_end || pos % columns > crtc.horz_disp_end;
	return 0x04 | (retrace ? 8 : 0) | (blank ? 1 : 0);
}

void CGenericVGA::update()
{
	unsigned width, height;
	{
		std::lock_guard<std::recursive_mutex> bus(cSystem->get_device_bus_mutex());
		auto& crtc = vga.crtc;
		if (!crtc.horz_disp_end || !crtc.vert_disp_end || !crtc.maximum_scan_line)
			return;

		crtc.start_addr = latch_start_addr();
		vga.attribute.pel_shift = vga.attribute.pel_shift_latch;
		const unsigned columns = crtc.horz_disp_end + 1;
		width = columns * character_width();
		height = crtc.vert_disp_end + 1;
		// The shared text renderer reads complete cells without wrapping VRAM.
		if (!vga.gc.alpha_dis)
		{
			const unsigned row_height = crtc.maximum_scan_line * (crtc.scan_doubling + 1);
			const unsigned last_row = (height - 1 + crtc.preset_row_scan) / row_height;
			if (crtc.start_addr + last_row * (offset() >> 1) + columns > vram_size / 2)
				return;
		}

		screen().set_visible_area(width, height);
		// CGA/mono index doubled rows before clipping. EGA/VGA can finish a character row.
		m_render_bitmap.allocate(width, height * (crtc.scan_doubling + 1) + 64);
		screen_update(screen(), m_render_bitmap, screen().visible_area());
		screen().tick_frame();
	}

	std::lock_guard<bx_gui_c> gui(m_output.display());
	m_output.present_argb32(m_render_bitmap.raw(), width, height);
	m_output.display().flush();
}

void CGenericVGA::run()
{
	while (!m_stop)
	{
		{
			std::lock_guard<bx_gui_c> gui(m_output.display());
			m_output.display().handle_events();
		}
		if (m_pause)
			m_pause_ack = true;
		else
		{
			m_pause_ack = false;
			update();
		}
		CThread::sleep(16);
	}
}

void CGenericVGA::start_threads()
{
	m_output.initialize(X_TILESIZE, Y_TILESIZE);
	m_output.invalidate_dimensions();
	m_pause_ack = false;
	m_pause = false;
	if (m_stop.exchange(false))
		m_thread.start(*this);
}

void CGenericVGA::stop_threads()
{
	if (cSystem->IsResetInProgress())
	{
		// Keep the GUI window alive while firmware resets the device.
		m_pause = true;
		while (!m_pause_ack && m_thread.isRunning())
			CThread::sleep(1);
		return;
	}
	m_stop = true;
	m_thread.join();
}

void CGenericVGA::check_state()
{
	if (!m_stop && !m_thread.isRunning())
		FAILURE(Thread, "VGA thread has died");
}

int CGenericVGA::SaveState(FILE* f)
{
	if (CPCIDevice::SaveState(f))
		return -1;
	return CSystemComponent::SaveState(f);
}

int CGenericVGA::RestoreState(FILE* f)
{
	if (CPCIDevice::RestoreState(f) || CSystemComponent::RestoreState(f))
		return -1;
	m_length = 0;
	vga.dac.dirty = 1;
	recompute_params();
	return 0;
}
