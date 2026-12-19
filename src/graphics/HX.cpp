/* ES40 emulator -- DEC HX TURBOchannel graphics
 * Copyright (C) 2026 by gdwnldsKSC
 * All rights reserved.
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
#include "graphics/HX.h"
#include <chrono>
#include <cstring>
#include <fstream>
#include <thread>

HX::HX(CConfigurator* cfg, TurboChannel::Slot connection, bx_gui_c& display)
  : CSystemComponent(cfg, &connection.system()), CDisplayOutputProvider(0, display, cfg), slot(connection),
    sfb(machine_config{}, "sfb", nullptr, 0), dac(machine_config{}, "ramdac", nullptr, 0)
{
  slot.map_pair(this, Dense, Sparse, 0, 0x400000); // PMAGB-BA requests one 4 MiB unit (EK-TCAAD-FS, Table 3-1).
  sfb.set_save_owner(*this);
  dac.set_save_owner(*this);
  sfb.int_cb().set([this](int level) { irq_asserted.store(level != 0); });
  slot.connect_irq([this] { return irq_asserted.load(); }); // TC0 IR follows the slot line (EK-D3SYS-PM, §3.3.7).
  slot.connect_reset(*this);
  dac.map(dac_map);
  save_item(frame, "frame");
}

HX::~HX()
{
  stop_threads();
}

void HX::init()
{
  const char* path = myCfg->get_text_value("rom", "pmagb-ba-rom.img");
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file)
    FAILURE_1(FileNotFound, "HX ROM file %s not found", path);
  if (file.tellg() != std::streamoff(rom.size()) ||
      !file.seekg(0).read(reinterpret_cast<char*>(rom.data()), rom.size()))
    FAILURE_1(Configuration, "HX requires a raw 128 KiB option ROM: %s", path);

  // All HX variants identify as PMAGB-BA (EK-TRBOC-MG, p. 5-2; EK-TCAAD-FS, Fig. 3-1).
  if (std::memcmp(&rom[0xf8], "\x01\x04\x10\x01\x55\x00\xaa\xff", 8) ||
      std::memcmp(&rom[0x108], "DEC     PMAGB-BATCF0", 20))
    FAILURE_1(Configuration, "Not a DEC PMAGB-BA TURBOchannel ROM: %s", path);
  printf("%s: DEC PMAGB-BA %.8s TCF0\n", devid_string, reinterpret_cast<const char*>(&rom[0x100]));

  sfb.start();
  dac.start();
  ResetPCI();
}

void HX::start_threads()
{
  m_output.initialize(X_TILESIZE, Y_TILESIZE);
  if (stop.exchange(false)) {
    dirty = true;
    worker.start(*this);
  }
}

void HX::stop_threads()
{
  stop = true;
  worker.join();
}

void HX::ResetPCI()
{
  std::lock_guard<std::mutex> lock(video_mutex);
  const bool previous_irq = sfb.interrupt();
  sfb.reset();
  if (previous_irq)
    slot.irq_changed();
  frame = 0;
  dac.set_frame_number(frame);
  dac.reset();
  dirty = true;
}

int HX::RestoreState(FILE* file)
{
  if (CSystemComponent::RestoreState(file) || !dac.valid_state())
    return -1;
  irq_asserted.store(sfb.interrupt());
  dac.set_frame_number(frame);
  dirty = true;
  return 0;
}

void HX::run()
{
  while (!stop) {
    const auto start = std::chrono::steady_clock::now();
    u64 period;
    bool present;
    bool irq_changed = false;
    {
      std::lock_guard<std::mutex> lock(video_mutex);
      period = sfb.frame_period_ns();
      if (period) {
        const bool previous_irq = sfb.interrupt();
        if (scanout.advance_retrace(frame))
          dirty = true;
        dac.set_frame_number(frame);
        irq_changed = previous_irq != sfb.interrupt();
      }
      present = dirty;
      if (present)
        scanout.render(frame);
      dirty = false;
    }
    if (irq_changed) {
      // Guest MMIO takes the bus before video_mutex.
      std::lock_guard<std::recursive_mutex> bus_lock(cSystem->get_device_bus_mutex());
      slot.irq_changed();
    }
    scanout.update_output(m_output, present);
    const u64 delay = period ? std::max<u64>(period, 1000000) : 16000000;
    std::this_thread::sleep_until(start + std::chrono::nanoseconds(delay));
  }
}

void HX::check_state()
{
  if (!stop && !worker.isRunning())
    FAILURE(Thread, "HX display thread has died");
}

std::string HX::snapshot_identity() const
{
  u64 hash = U64(14695981039346656037);
  for (u8 byte : rom)
    hash = (hash ^ byte) * U64(1099511628211);
  return CSystemComponent::snapshot_identity() + ":" + std::to_string(hash);
}

bool HX::decodes_memory_access(int index, u64 address, int dsize, bool) const noexcept
{
  return (dsize == 32 || dsize == 64) && !(address & ((index == Sparse || dsize == 64) ? 7 : 3));
}

u32 HX::read_word(u32 offset)
{
  if ((offset >> 2) < rom.size())
    return rom[offset >> 2]; // One byte on D<7:0> per TC longword (EK-TCAAD-FS, Table 3-1).
  if (offset - asic_base < asic_size)
    return sfb.read((offset - asic_base) >> 2);
  if (offset - ramdac_base < ramdac_size)
    return dac_map.read_byte((offset >> 2) & 3); // Four byte ports on D<7:0> (EK-D3SYS-PM, §6.5).
  if (offset - framebuffer_base < decsfb_device::vram_size)
    return sfb.vram_r((offset - framebuffer_base) >> 2);
  report_graphics_access(devid_string, m_unimplemented_seen, m_unimplemented_printed, "HX", offset, 0, false);
  return 0xffffffffU;
}

void HX::write_word(u32 offset, u32 value, u32 mask)
{
  if (offset - asic_base < asic_size)
    sfb.write((offset - asic_base) >> 2, value, mask);
  else if (offset - ramdac_base < ramdac_size) {
    if (mask & 0xff)
      dac_map.write_byte((offset >> 2) & 3, u8(value));
  } else if (offset - framebuffer_base < decsfb_device::vram_size)
    sfb.vram_w((offset - framebuffer_base) >> 2, value, mask);
  else
    report_graphics_access(devid_string, m_unimplemented_seen, m_unimplemented_printed, "HX", offset, value, true);
}

u64 HX::ReadMem(int index, u64 address, int dsize)
{
  std::lock_guard<std::mutex> lock(video_mutex);
  const u32 offset = u32(index == Sparse ? address >> 1 : address);
  const u32 lanes = index == Sparse ? slot.sparse_read_lanes() : 0xffffffffU;
  if (!(lanes & 0xff) && offset - ramdac_base < ramdac_size)
    return 0; // A masked byte 0 must not advance the Bt459 port (EK-D3SYS-PM, §§6.5, 9.4.5.2).
  const u32 low = read_word(offset) & lanes;
  if (dsize == 32)
    return low;
  // Sparse LDQ repeats one TC longword; dense LDQ reads two (EK-D3SYS-PM, Tables 75-76).
  return low | (u64(index == Sparse ? low : read_word(offset + 4)) << 32);
}

void HX::WriteMem(int index, u64 address, int dsize, u64 data)
{
  std::lock_guard<std::mutex> lock(video_mutex);
  const bool previous_irq = sfb.interrupt();
  const u32 offset = u32(index == Sparse ? address >> 1 : address);
  // Sparse STQ enables individual bytes of the low longword with bits 35:32 (EK-D3SYS-PM, Table 76).
  const u32 mask = index == Sparse && dsize == 64 ? TurboChannel::enabled_bytes(u32(data >> 32)) : 0xffffffffU;
  write_word(offset, u32(data), mask);
  if (index == Dense && dsize == 64)
    write_word(offset + 4, u32(data >> 32), mask);
  if (previous_irq != sfb.interrupt())
    slot.irq_changed();
  dirty = true;
}
