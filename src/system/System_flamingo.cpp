/* ES40 emulator -- DEC 3000 Models 500/500S system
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
#include "system/System_flamingo.h"
#include "system/Dec3000IOCTL.h"
#include "system/Dec3000MCR.h"
#include "system/Dec3000TC.h"
#include "system/IOCTLFlash.h"
#include "system/TCDS53C94.h"
#include "config/Configurator.h"
#include "graphics/CXTurbo.h"

class FlamingoIOCTL final : public Dec3000IOCTL
{
public:
  FlamingoIOCTL(CConfigurator* cfg, TurboChannel::Slot slot) : Dec3000IOCTL(cfg, slot)
  {
    const char* position = cfg->get_text_value("switch.s3", "right");
    if (!strcasecmp(position, "left"))
      console_strap = 1U << 3; // S3 left selects the SCC1-B alternate console (EK-FLAMI-SV, p. 3–64; EK-D3SYS-PM, §7.3.12).
    else if (strcasecmp(position, "right"))
      FAILURE(Configuration, "Flamingo switch.s3 must be left or right");

    // Slot 7 has separate IOCTL and SFB ROM windows, not an SSR<9> bank select (EK-D3SYS-PM, Tables 14, 16; §7.3.11).
    const char* io_path = cfg->get_text_value("rom.flash0", "");
    if (*io_path) {
      io_rom.emplace(io_path);
      slot.map_pair(this, DenseROM, SparseROM, 0, Intel28F020::capacity);
    }
    const char* sys_path = cfg->get_text_value("rom.flash2", "");
    if (*sys_path) {
      sys_rom.emplace(sys_path);
      slot.map_pair(this, DenseSysROM, SparseSysROM, 0x2000000, 4 * Intel28F020::capacity);
    }
    slot.map_pair(this, DenseCSR, SparseCSR, 0x40000, 0x194);
    slot.connect_reset(*this);
    save_item(support, "ssr");
    save_item(interrupt_mask, "simr");
    register_lance(); // Slot 7 RDP and RAP at 1.E00C.0000 and 1.E00C.0004 (EK-D3SYS-PM, §7.5, Table 21).
    save_item(dma_transmit_pointer[0], "scc.dma_tx_pointer");
    save_item(dma_receive_pointer[0], "scc.dma_rx_pointer");
    save_item(dma_transmit_pointer[1], "printer.dma_tx_pointer");
    save_item(dma_receive_pointer[1], "printer.dma_rx_pointer");
    save_item(dma_interrupts, "scc.dma_interrupts");
    register_isdn(); // Slot 7 AM79C30A at 1.E024.0000 (EK-D3SYS-PM, §7.8.2, Table 29).
    register_serial();
    register_clock("flamingo-toy.rom", DenseTOY, SparseTOY);
  }

  void load_firmware(char* system_ram, char* io_ram) const
  {
    dec3000_load_firmware(es40_flash::flamingo, sys_rom, io_rom, system_ram, io_ram);
  }

  std::string snapshot_identity() const override
  {
    std::string id = CSystemComponent::snapshot_identity() + ":DS1287A:" + (io_rom ? std::to_string(io_rom->image_hash()) : "")
      + ':' + (sys_rom ? std::to_string(sys_rom->image_hash()) : "") + station_rom_identity();
    if (console_strap)
      id += ":S3:left";
    return id;
  }

  bool decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept override
  {
    const bool sparse = is_sparse(index);
    if ((dsize != 32 && dsize != 64) || (address & (sparse || dsize == 64 ? 7 : 3)))
      return false;
    const u64 offset = sparse ? address >> 1 : address;
    if (is_esar(index))
      return !write && offset < station_rom.size() * 4;
    if (is_lance(index))
      return lance_selected();
    if (is_isdn(index))
      return true;
    if (index == DenseTOY || index == SparseTOY)
      return offset < sizeof(rtc.state.regs) * 4; // RTC and 50 bytes of NVR (EK-D3SYS-PM, Tables 26, 66).
    if (index == DenseCSR || index == SparseCSR)
      return offset == 0x20 || offset == 0x30 || offset == 0x40 // LDP and communication port 1 TX/RX pointers (EK-D3SYS-PM, §§7.3.1–3).
          || offset == 0x50 || offset == 0x60 // Printer port TX/RX pointers (EK-D3SYS-PM, §§7.3.4–5).
          || offset == 0x80 || offset == 0x90 // ISDN TX and TX buffer pointers (EK-D3SYS-PM, §§7.3.6–7).
          || offset == 0xa0 || offset == 0xb0 // ISDN RX and RX buffer pointers (EK-D3SYS-PM, §§7.3.8–9).
          || offset == 0xc0 || offset == 0xd0 || offset == 0xe0 || offset == 0xf0 // System data buffers 0–3 (EK-D3SYS-PM, §7.3.10).
          || offset == 0x100 || offset == 0x110 || offset == 0x120 // SSR, SIR and SIMR (EK-D3SYS-PM, §§7.3.11–13).
          || offset == 0x140 || offset == 0x150 // ISDN transmit and receive data (EK-D3SYS-PM, §§7.3.15–16).
          || offset == 0x160 // LANCE I/O slot (EK-D3SYS-PM, §7.3.17).
          || offset == 0x180 || offset == 0x190; // SCC-0 and SCC-1 DMA slots (EK-D3SYS-PM, §§7.3.18–19).
    // SCC0-A carries the mouse and SCC1-A the keyboard; SRM resets SCC0 through SCC0-B (EK-D3SYS-PM, Tables 24, 34; UM010901, §5.2.12).
    return is_scc(index) || index == DenseROM || index == SparseROM || index == DenseSysROM || index == SparseSysROM;
  }

  u64 ReadMem(int index, u64 address, int dsize) override
  {
    const bool sparse = is_sparse(index);
    const u32 offset = u32(sparse ? address >> 1 : address);
    const u32 lanes = sparse ? tc_slot.sparse_read_lanes() : 0xffffffffU;
    const bool clock = index == DenseTOY || index == SparseTOY;
    if (clock && !(lanes & 0xff))
      return 0; // A masked register C read must not acknowledge IRQ1 (EK-D3SYS-PM, §§9.5.2.7, 17.5).
    const bool poll = is_scc(index) || is_isdn(index) || ((index == DenseCSR || index == SparseCSR) && offset == 0x110);
    if (clock || poll || is_lance(index))
      refresh_devices();
    const u32 low = read_word(index, offset, lanes) & lanes;
    // Dense LDQ reads two longwords; sparse LDQ repeats one (EK-D3SYS-PM, Tables 75–76).
    u64 value = low;
    if (dsize == 64)
      value |= u64(sparse ? low : read_word(index, offset + 4, lanes)) << 32;
    if (poll)
      tc_slot.irq_changed();
    if (clock) {
      update_clock_irq();
      if (offset == 0x30)
        device_wakeup.notify();
    }
    return value;
  }

  void WriteMem(int index, u64 address, int dsize, u64 data) override
  {
    if (index == DenseROM || index == SparseROM || index == DenseSysROM || index == SparseSysROM)
      return; // Both ROM write-enable jumpers are disabled (EK-D3SYS-PM, §§6.6, 9.5.2).
    const bool sparse = is_sparse(index);
    const u32 offset = u32(sparse ? address >> 1 : address);
    // Sparse STQ enables RTC D<7:0>, SCC/ISDN D<15:8> and LANCE D<15:0> (EK-D3SYS-PM, §§9.5.2.2, 9.5.2.4, 9.5.2.7–8, Table 76).
    const u32 mask = TurboChannel::sparse_write_lanes(sparse, dsize, data);
    refresh_devices();
    if (index == DenseTOY || index == SparseTOY) {
      if (mask & 0xff)
        rtc.write(offset >> 2, u8(data));
      if (!sparse && dsize == 64)
        rtc.write((offset >> 2) + 1, u8(data >> 32));
      device_wakeup.notify();
    } else if (is_lance(index)) {
      write_lance(offset, u32(data), mask);
      if (!sparse && dsize == 64)
        write_lance(offset + 4, u32(data >> 32), 0xffffffffU);
    } else if (is_isdn(index)) {
      write_isdn(offset, u32(data), mask);
      if (!sparse && dsize == 64)
        write_isdn(offset + 4, u32(data >> 32), 0xffffffffU);
    } else if (is_scc(index)) {
      write_scc(index, offset, u32(data), mask);
      if (!sparse && dsize == 64)
        write_scc(index, offset + 4, u32(data >> 32), 0xffffffffU);
    } else {
      write_csr(offset, u32(data), offset == 0x100 ? mask & support_mask : mask);
    }
    service_scc_dma();
    tc_slot.irq_changed();
    update_clock_irq();
  }

  int RestoreState(FILE* file) override
  {
    if (Dec3000IOCTL::RestoreState(file) || (dma_interrupts & ~(common_dma_interrupts | printer_dma_interrupts)))
      return -1;
    return (support & ~support_mask) ? -1 : 0;
  }

private:
  u32 read_word(int index, u32 offset, u32 lanes)
  {
    if (index == DenseROM || index == SparseROM)
      return io_rom->read_word(offset, support);
    if (index == DenseSysROM || index == SparseSysROM)
      return sys_rom->read_byte(offset >> 2); // SFB presents one byte per longword on D<7:0> (EK-D3SYS-PM, §6.6).
    if (is_esar(index))
      return station_rom[offset >> 2]; // Each ESAR octet occupies D<7:0> of one longword (EK-D3SYS-PM, §7.4, Table 19).
    if (is_lance(index))
      return read_lance(offset);
    if (is_isdn(index))
      return read_isdn(offset, lanes);
    if (index == DenseTOY || index == SparseTOY)
      return rtc.read(offset >> 2);
    if (is_scc(index))
      return read_scc(index, offset, lanes);
    return read_csr(offset);
  }

  static constexpr u32 diagnostic_leds = 0xff; // SSR<7:0> drive the two front-panel hex digits (EK-D3SYS-PM, §§7.3.11, 9.5.2.10).
  static constexpr u32 support_mask = rom_controls | scc_reset_n | rtc_reset_n | diagnostic_leds // SSR<26:24> select ROM bytes; <11:10> release SCCs and RTC (EK-D3SYS-PM, §7.3.11).
    | lance_reset_n | lance_dma_enable // SSR<8> releases the LANCE from hard reset and SSR<16> enables DMA (EK-D3SYS-PM, §7.3.11).
    | isdn_reset_n | isdn_rx_enable | isdn_tx_enable // SSR<12> releases ISDN and <20:19> enable TX/RX DMA (EK-D3SYS-PM, §7.3.11).
    | comm_dma_enable | printer_dma_enable; // SSR<31:28> enable SCC0-B and SCC1-B DMA (EK-D3SYS-PM, §§7.3.11, 9.5.2.5–6).
  static constexpr u32 printer_dma_interrupts = 0x0f000000U; // SIR<27:24> add printer DMA events to the shared communication bits (EK-D3SYS-PM, §7.3.12).
  std::optional<IOCTLFlash> io_rom, sys_rom;
};

static unsigned checked_memory_bits(u64 bits)
{
  if (bits < 25 || bits > 30) // Installed memory ranges from 32 to 1024 MiB (EK-D3SYS-PM, §1.3).
    FAILURE(Configuration, "Flamingo memory.bits must be 25 through 30 (32 to 1024 MiB)");
  return static_cast<unsigned>(bits);
}

Flamingo::Flamingo(CConfigurator* cfg)
  : CSystem(cfg, ~U64(0), checked_memory_bits(cfg->get_num_value("memory.bits", false, 25)))
{
}

Flamingo::~Flamingo()
{
  if (graphics)
    graphics->stop_threads();
  if (io_control)
    io_control->stop_threads();
  destroy_components();
}

KeyboardInput* Flamingo::keyboard_input()
{
  return io_control ? io_control->keyboard_input() : nullptr;
}

MouseInput* Flamingo::mouse_input()
{
  return io_control ? io_control->mouse_input() : nullptr;
}

QueuedInput* Flamingo::queued_input()
{
  return io_control;
}

bool Flamingo::read_diagnostics(u8& code) const
{
  if (!io_control)
    return false;
  code = io_control->diagnostic_code();
  return true;
}

int Flamingo::service_device_deadlines(std::chrono::steady_clock::time_point now, int budget)
{
  return io_control->service_clock(now, budget);
}

void Flamingo::attach_board_devices(CConfigurator* cfg)
{
  dec3000_tc_options<0, 1, 2, 3, 4, 5>(tc);
  mcr = new Dec3000MCR<8>(cfg, this, [this] { refresh_memory_map(); });
  refresh_memory_map();
  // Sample completed frames before SRM polls IR<8> for vertical blank (EK-D3SYS-PM, §§3.3.7, 6.4.9; Bt459 p. 4-176).
  new TC0Registers(cfg, this, tc, [this] { graphics->sync_retrace(); });
  tcds = new TCDS53C94(cfg, dec3000_tc_slot<6>(tc), TCDS53C94::Channels::AB); // Slot 6 TCDS includes IMER and both 53C94s (EK-D3SYS-PM, §§8.2.2, 8.3).
  io_control = new FlamingoIOCTL(cfg, dec3000_tc_slot<7>(tc));
  // CXTurbo shares slot 7 with IOCTL but drives IR<8> (EK-D3SYS-PM, §§2.4, 3.3.1, 3.3.7).
  graphics = new CXTurbo(cfg, dec3000_tc_slot<7, 8>(tc), CXTurbo::Mapping::WithSparseSpace);
  // Reserve the SRM display before an HX card claims the first output.
  if (graphics_multihead_enabled())
    graphics->bind_display();
}

CDiskController& Flamingo::scsi_controller()
{
  return *tcds;
}

void Flamingo::bind_board_devices()
{
  graphics->bind_display();
}

CSystem::Ev4SromFormat Flamingo::ev4_srom_format(u64 bytes, size_t) const noexcept
{
  // One EPROM holds eight serial programs; D0 selects power-up (EK-D3SYS-PM, §§1.3, 13.1).
  return bytes == 65536 ? Ev4SromFormat::ParallelPromD0 : Ev4SromFormat::Invalid;
}

int Flamingo::LoadROM()
{
  if (!config()->get_bool_value("boot.direct_srm", false))
    return 0;

  dec3000_direct_srm(*this, *mcr, *io_control, bank_bytes, fitted_banks);
  printf("%%FLAM-I-DIRECTSRM: Starting SYSROM in PALmode at physical 0x4000.\n");
  return 0;
}

void Flamingo::ResetMem(unsigned int membits)
{
  CSystem::ResetMem(checked_memory_bits(membits));
  if (mcr)
    mcr->ResetPCI();
}

void Flamingo::refresh_memory_map()
{
  const u64 installed = U64(1) << get_memory_bits();
  // Each SIMM octet has up to two logical banks (EK-FLAMI-SV, Fig. 2–13; EK-D3SYS-PM, §4.1).
  bank_bytes = installed < (U64(128) << 20) ? U64(32) << 20 : U64(128) << 20;
  fitted_banks = unsigned(installed / bank_bytes);
  linear_bytes = 0;
  while (linear_bytes < installed && ram_offset(linear_bytes) == linear_bytes)
    linear_bytes += U64(8) << 20; // PA<23> is the lowest bank compare bit (EK-D3SYS-PM, §4.1.1).
  ram_mapping_changed();
}

u64 Flamingo::ram_offset(u64 address) const noexcept
{
  // PA<30> selects the uncached alias; tag diagnostics and TURBOchannel space are not RAM (EK-D3SYS-PM, Table 5).
  const u64 offset = address & ~U64(0x40000000);
  return mcr && !(offset >> 30) ? mcr->translate(offset, bank_bytes, fitted_banks) : ~U64(0);
}

bool Flamingo::lock_addresses_match(int, u64 locked, u64 address) const
{
  return dec3000_ram_lock_matches(*this, locked, address);
}

void Flamingo::pio_write(u64 address, int dsize, u64 data, CSystemComponent* source)
{
  // The LLSC diagnostic checks that an intervening I/O write breaks the lock (EK-FLAMI-SV, p. C–48).
  dec3000_break_lock_on_tc_write(*this, address, source);
  CSystem::pio_write(address, dsize, data, source);
}
