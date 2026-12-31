/* ES40 emulator -- DEC 3000-300 Pelican system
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
#include "CPU/AlphaCPU.h"
#include "system/System_pelican.h"
#include "system/Dec3000TC.h"
#include "system/PelicanIOCTL.h"
#include "system/TCDS53C94.h"
#include "graphics/CXTurbo.h"
#include <sstream>

class Pelican::Registers final : public CSystemComponent
{
  enum { MemoryAndLeds, Interrupt, SparseInterrupt, Options };
  static constexpr u32 timeout = 1U << 29;
public:
  Registers(CConfigurator* cfg, Pelican& system) : CSystemComponent(cfg, &system), board(system)
  {
    // MCR and LED occupy consecutive dense quadwords in slot 7 (EK-D3SYS-PM, Tables 6 and 9).
    const auto slot = dec3000_tc_slot<7>(board.tc);
    system.RegisterMemory(this, Options, U64(0x100000000), 0x80000000); // Windows 0–1 have connectors; 2–3 have no responder (EK-D3SYS-PM, Table 6).
    slot.map_dense(this, MemoryAndLeds, 0x10, 16);
    slot.map_dense(this, Interrupt, 0, 16); // IR and TCSR (EK-D3SYS-PM, Table 9).
    slot.map_sparse(this, SparseInterrupt, 0, 16); // I21F's SCSI test reads IR via descriptor 4 (0x19c50); S889 PAL reads TCSR at 1.F000.0008.
    save_item(board.lit_leds, "lit_leds");
    save_item(timeout_pending, "timeout_pending");
    save_item(active_port, "tcsr");
  }

  bool uses_subtractive_decode(int index, u64, int, bool) const noexcept override { return index == Options; }

  bool decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept override
  {
    if (index == Options)
      return dec3000_tc_cycle(address, dsize, 0x04000000);
    if (index != MemoryAndLeds)
      return (address == 0 || (!write && address == 8)) && (dsize == 32 || (index == Interrupt && dsize == 64));
    return (dsize == 32 || dsize == 64) && address == (write ? 8u : 0u);
  }

  u64 ReadMem(int index, u64 address, int dsize) override
  {
    if (index == Options) {
      io_timeout(address);
      return dsize == 64 ? ~U64(0) : 0xffffffffU;
    }
    if (index != MemoryAndLeds) {
      if (address == 8)
        return active_port;
      if (board.graphics)
        board.graphics->sync_retrace();
      // IR<4:2> report slot 5 I/O, TCDS and CXTurbo; IR<1:0> report options (EK-D3SYS-PM, §3.2.1).
      return board.tc.interrupt_lines() | (timeout_pending ? timeout : 0);
    }
    return board.population.size_straps;
  }

  void WriteMem(int index, u64 address, int, u64 data) override
  {
    if (index == Options) {
      io_timeout(address);
      return;
    }
    if (index != MemoryAndLeds) {
      if (timeout_pending && (data & timeout))
        set_timeout(false); // IR<29> is write-one-to-clear (EK-D3SYS-PM, §3.2.1).
      return;
    }
    // LED[7:0] occupies bits 23:16 and each zero lights one LED (EK-D3SYS-PM, §3.2.4).
    const u8 lit = static_cast<u8>(~(data >> 16));
    if (board.lit_leds != lit) {
      board.lit_leds = lit;
      printf("%%PEL-I-LED: %02X\n", static_cast<unsigned>(lit));
    }
  }

  void ResetPCI() override
  {
    board.lit_leds = 0xff;
    active_port = 0;
    set_timeout(false);
  }

  void finalize_restore() noexcept override { set_timeout(timeout_pending); }

  std::string snapshot_identity() const override
  {
    return CSystemComponent::snapshot_identity() + ":" + std::to_string(board.population.bytes)
      + ":" + std::to_string(board.population.size_straps);
  }

private:
  void io_timeout(u64 address)
  {
    // TCSR locks the first failing port until IR<29> clears; unused windows select no port (EK-D3SYS-PM, §§3.2.1–2).
    if (!timeout_pending) {
      const unsigned window = unsigned(address >> 29);
      active_port = window < 2 ? 1U << window : 0;
      set_timeout(true);
    }
  }

  void set_timeout(bool pending)
  {
    timeout_pending = pending;
    if (board.get_cpu_num())
      board.get_cpu(0)->irq_h(4, pending, 0); // Hard error interrupt (EK-D3SYS-PM, §9.4.3).
  }

  Pelican& board;
  bool timeout_pending = false;
  u32 active_port = 0;
};

unsigned Pelican::MemoryPopulation::backing_bits() const
{
  unsigned bits = 24;
  while ((U64(1) << bits) < bytes)
    ++bits;
  return bits;
}

Pelican::MemoryPopulation Pelican::MemoryPopulation::from_bits(u64 bits)
{
  if (bits < 24 || bits > 28)
    FAILURE(Configuration, "Pelican memory.bits must be 24 through 28 (16 to 256 MiB)");
  const u64 bytes = U64(1) << bits;
  const unsigned large_pairs = static_cast<unsigned>(bytes >> 26);
  return {bytes, static_cast<u8>((1u << large_pairs) - 1)};
}

Pelican::MemoryPopulation Pelican::MemoryPopulation::from_config(CConfigurator* cfg)
{
  const char* pairs = cfg->get_text_value("memory.pairs");
  if (!pairs)
    return from_bits(cfg->get_num_value("memory.bits", false, 25));
  if (cfg->get_text_value("memory.bits"))
    FAILURE(Configuration, "Choose either memory.pairs or memory.bits for Pelican RAM");

  // Up to four matched SIMM pairs are populated from slot zero, largest first (EK-PELCN-OG, p. 2-34).
  std::istringstream input(pairs);
  MemoryPopulation installed{};
  unsigned previous = 64;
  for (unsigned slot = 0; ; ++slot) {
    unsigned mib;
    if (slot == 4 || !(input >> mib) || (mib != 16 && mib != 64) || mib > previous)
      FAILURE(Configuration, "Pelican memory.pairs requires one to four 64 or 16 MiB pairs, largest first");
    previous = mib;
    installed.bytes += u64(mib) << 20;
    // Each set MCR bit identifies a 64 MiB pair; small and empty pairs both read zero (EK-D3SYS-PM, §3.2.3).
    if (mib == 64)
      installed.size_straps |= 1u << slot;
    input >> std::ws;
    if (input.eof())
      return installed;
    if (input.get() != ',')
      FAILURE(Configuration, "Separate Pelican memory.pairs capacities with commas");
  }
}

Pelican::Pelican(CConfigurator* cfg) : Pelican(cfg, MemoryPopulation::from_config(cfg))
{
}

Pelican::Pelican(CConfigurator* cfg, MemoryPopulation installed)
  : CSystem(cfg, ~U64(0), installed.backing_bits()), population(installed),
    tc(*this, [this] { update_io_irq(); }), direct_srm(cfg->get_bool_value("boot.direct_srm", false))
{
  if (direct_srm && cfg->get_text_value("rom.srom"))
    FAILURE(Configuration, "Choose either Pelican boot.direct_srm or rom.srom");
}

Pelican::~Pelican()
{
  if (graphics)
    graphics->stop_threads();
  if (io_control)
    io_control->stop_threads();
  destroy_components();
}

void Pelican::attach_board_devices(CConfigurator* cfg)
{
  dec3000_tc_options<0, 1>(tc);
  new Registers(cfg, *this);
  io_control = new PelicanIOCTL(cfg, dec3000_tc_slot<5, 4>(tc));
  graphics = new CXTurbo(cfg, dec3000_tc_slot<6, 2>(tc), CXTurbo::Mapping::WithSlotBaseAlias);
  // Reserve the SRM display before an HX card claims the first output.
  if (graphics_multihead_enabled())
    graphics->bind_display();
  tcds = new TCDS53C94(cfg, dec3000_tc_slot<4, 3>(tc), TCDS53C94::Channels::A);
}

CDiskController& Pelican::scsi_controller()
{
  return *tcds;
}

void Pelican::bind_board_devices()
{
  graphics->bind_display();
}

void Pelican::update_io_irq(bool force)
{
  const bool level = tc.interrupt_lines() != 0;
  if (get_cpu_num() && (force || level != io_irq_asserted)) {
    io_irq_asserted = level;
    get_cpu(0)->irq_h(3, level, 0); // TURBOchannel interrupt sources share IRQ3 (EK-D3SYS-PM, §§3.2.1, 17.5).
  }
}

int Pelican::service_device_deadlines(std::chrono::steady_clock::time_point now, int budget)
{
  return io_control->service_clock(now, budget);
}

void Pelican::finish_board_restore()
{
  srom_tx_position = 0;
  update_io_irq(true);
}

MouseInput* Pelican::mouse_input()
{
  return io_control ? io_control->mouse_input() : nullptr;
}

QueuedInput* Pelican::queued_input()
{
  return io_control;
}

KeyboardInput* Pelican::keyboard_input()
{
  return io_control ? io_control->keyboard_input() : nullptr;
}

// Passively monitor the separate SROM port; the M300 SROM writes once per serial bit (EK-D3SYS-PM, Table 3).
void Pelican::observe_srom_tx(bool level)
{
  if (srom_tx_position == 0) {
    if (!level) {
      srom_tx_byte = 0;
      ++srom_tx_position;
    }
  } else if (srom_tx_position <= 8) {
    srom_tx_byte |= unsigned(level) << (srom_tx_position - 1);
    ++srom_tx_position;
  } else {
    if (level) {
      putchar(srom_tx_byte);
      fflush(stdout);
    }
    srom_tx_position = 0;
  }
}

int Pelican::LoadROM()
{
  srom_tx_position = 0;
  if (direct_srm) {
    // V7's decompressor runs in PALmode in low RAM before MACHINE_RESET (EK-D3SYS-PM, §§12.1, 14.1).
    constexpr u64 system_base = 0x4000;
    io_control->load_firmware(PtrToMem(system_base), PtrToMem(0x44000));
    // S889 saves R20 at 0x580c8 and reads its low longword as installed MiB at 0x6659c (EK-D3SYS-PM, §12.1).
    get_cpu(0)->set_r(20, population.bytes >> 20);
    // HACK FOR DIRECT SRM BOOT: SUPPLY THE BANK REGISTERS NORMALLY SET BY THE M300 SROM
    unsigned bank_masks = 0;
    u64 bank_sizes = 0;
    unsigned remaining_mib = static_cast<unsigned>(population.bytes >> 20);
    for (unsigned bank = 0; remaining_mib != 0; ++bank) {
      const bool large = (population.size_straps & (1u << (bank / 2))) != 0;
      bank_masks |= 1u << (bank + (large ? 0 : 8));
      bank_sizes |= u64(large ? 0x80 : 0x40) << (bank * 8);
      remaining_mib -= large ? 32 : 8;
    }
    get_cpu(0)->set_r(24, bank_masks);
    get_cpu(0)->set_r(28, bank_sizes);
    get_cpu(0)->set_PAL_BASE(system_base);
    get_cpu(0)->set_pc(system_base | 1);
    printf("%%PEL-I-DIRECTSRM: Starting SYSROM in PALmode at physical 0x4000.\n");
    return 0;
  }
  const char* path = config()->get_text_value("rom.srom");
  if (!path || !*path)
    FAILURE(Configuration, "DEC 3000-300 Pelican cold boot requires the M300 CPU SROM (rom.srom)");
  return 0;
}

void Pelican::ResetMem(unsigned int membits)
{
  if (membits != population.backing_bits())
    population = MemoryPopulation::from_bits(membits);
  CSystem::ResetMem(membits);
}

u64 Pelican::ram_offset(u64 address) const noexcept
{
  // Physical bit 30 selects the uncached window onto the same installed RAM (EK-D3SYS-PM, Table 5).
  const u64 offset = address & ~U64(0x40000000);
  return offset < population.bytes ? offset : ~U64(0);
}

bool Pelican::lock_addresses_match(int, u64 locked, u64 address) const
{
  return dec3000_ram_lock_matches(*this, locked, address);
}

void Pelican::pio_write(u64 address, int dsize, u64 data, CSystemComponent* source)
{
  dec3000_break_lock_on_tc_write(*this, address, source);
  CSystem::pio_write(address, dsize, data, source);
}

u8 Pelican::diagnostic_leds()
{
  std::lock_guard<std::recursive_mutex> guard(get_device_bus_mutex());
  return lit_leds;
}
