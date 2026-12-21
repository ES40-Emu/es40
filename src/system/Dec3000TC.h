/* ES40 emulator -- DEC 3000 TURBOchannel slot addressing and host registers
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

#ifndef ES40_DEC3000_TC_H
#define ES40_DEC3000_TC_H

#include "CPU/AlphaCPU.h"
#include "chipset/TurboChannel.h"
#include "emu/SystemComponent.h"
#include <algorithm>
#include <bitset>
#include <functional>
#include <utility>

inline bool dec3000_ram_lock_matches(const CSystem& system, u64 locked, u64 address)
{
  // A RAM LDx_L/STx_C pair is guaranteed within one aligned 16-byte block (Alpha A.R.M. §§4.2.4–5).
  return (locked ^ address) < 16 && system.ram_offset(address) < (U64(1) << system.get_memory_bits());
}

inline void dec3000_break_lock_on_tc_write(CSystem& system, u64 address, CSystemComponent* source)
{
  // An intervening CPU write to TURBOchannel I/O breaks the lock (EK-PELCN-SV p. 3–24; EK-SNDPR-SV p. B–47; EK-D3SYS-PM §2.4).
  if ((address >> 32) == 1 && system.get_cpu_num() && source == system.get_cpu(0))
    system.cpu_clear_lock(0);
}

// PA<31:29> selects the window, PA<28> selects sparse space; IRQ wiring is board-specific (EK-D3SYS-PM, §2.4).
template<unsigned Window, unsigned Line = Window>
TurboChannel::Slot dec3000_tc_slot(TurboChannel& bus)
{
  static_assert(Window < 8 && Line < 9, "invalid DEC 3000 TURBOchannel connection");
  constexpr u64 dense = U64(0x100000000) + (u64(Window) << 29);
  return bus.slot(Line, dense, TurboChannel::SparseWindow{dense + 0x10000000, 2});
}

// List option windows in rear-panel order; integrated devices have no connector (EK-D3SYS-PM, Tables 6, 7 and 65).
template<unsigned... Windows>
void dec3000_tc_options(TurboChannel& bus)
{
  (bus.add_option_slot(dec3000_tc_slot<Windows>(bus)), ...);
}

// Normalize a slot-relative I/O address to the dense byte offset (EK-D3SYS-PM, §§2.3–4).
inline u32 dec3000_tc_offset(u64 address)
{
  return u32(address & 0x0fffffff) >> ((address >> 28) & 1);
}

inline bool dec3000_tc_cycle(u64 address, int dsize, unsigned dense_bytes)
{
  const bool sparse = (address & 0x10000000) != 0;
  return (dsize == 32 || dsize == 64) && !(address & (sparse || dsize == 64 ? 7 : 3))
    && dec3000_tc_offset(address) < dense_bytes;
}

// The 400/500 TC0 interface shares slot 6 with TCDS (EK-D3SYS-PM, Tables 7 and 10).
class TC0Registers final : public CSystemComponent
{
public:
  TC0Registers(CConfigurator* cfg, CSystem* system, TurboChannel& tc, std::function<void()> sync = {})
    : CSystemComponent(cfg, system), bus(tc), sync_irq_sources(std::move(sync))
  {
    const auto slot = dec3000_tc_slot<6>(bus);
    system->RegisterMemory(this, Options, U64(0x100000000), 0xc0000000); // Option windows 0–5 precede TCDS (EK-D3SYS-PM, Table 7).
    slot.map_pair(this, SlotMode, SlotMode | Sparse, 0x2000000, 8); // IOSLOT (EK-D3SYS-PM, Table 10).
    slot.map_pair(this, Config, Config | Sparse, 0x2000008, 8); // TCCONFIG (EK-D3SYS-PM, §3.3.2).
    slot.map_pair(this, FailingAddress, FailingAddress | Sparse, 0x2000010, 8); // FADR (EK-D3SYS-PM, §3.3.3).
    slot.map_pair(this, Error, Error | Sparse, 0x2000018, 8); // TCEREG (EK-D3SYS-PM, §3.3.4).
    slot.map_pair(this, SlotMask, SlotMask | Sparse, 0x2000020, 8);
    slot.map_pair(this, Read, Read | Sparse, 0x2400000, 8); // Dense IMR, sparse IR (EK-D3SYS-PM, §§3.3.6–7).
    slot.map_pair(this, ReadClear, ReadClear | Sparse, 0x2600000, 8); // Read and clear (EK-D3SYS-PM, Tables 11–12).
    slot.map_pair(this, SgMap, SgMap | Sparse, 0x2800000, sizeof(sgmap)); // EK-D3SYS-PM, Table 13.
    slot.map_pair(this, Reset, Reset | Sparse, 0x2a00000, 8); // Write-only TCRESET (EK-D3SYS-PM, §3.3.9).
    bus.connect_host([this] { update_interrupts(); },
      [this](unsigned line, u64 address, bool write) { return dma_address(line, address, write); }, is_slot_io);
    save_item(status, "ir_status");
    save_item(imr, "imr");
    save_item(sgmap, "sgmap");
    save_item(ioslot, "ioslot");
    save_item(tcconfig, "tcconfig");
    save_item(fadr, "fadr");
    save_item(tcereg, "tcereg");
    save_item(reset_remaining_ns, "reset_remaining_ns");
  }

  bool uses_subtractive_decode(int index, u64, int, bool) const noexcept override { return index == Options; }

  bool decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept override
  {
    if (index == Options)
      return dec3000_tc_cycle(address, dsize, 0x02000000);
    const int reg = index & ~Sparse;
    if (dsize != 32 && dsize != 64)
      return false;
    if (reg == Reset)
      return write && address == 0;
    if (reg == SgMap) {
      const bool sparse = (index & Sparse) != 0;
      return address < sizeof(sgmap) * (sparse ? 2 : 1) && !(address & (sparse || dsize == 64 ? 7 : 3));
    }
    return address == 0 && (!write || (reg != Read && reg != ReadClear));
  }

  void latch_status(u32 bits)
  {
    status |= bits & status_mask;
    update_interrupts();
  }

  enum class Transfer : u32 { IORead, IOWrite, DMARead, DMAWrite };

  void latch_error(u32 reasons, unsigned slot, Transfer transfer, u32 address_cycle, u32 dma_offset = 0, u32 syndrome = 0)
  {
    // IR records subsequent errors without overwriting the first transaction (EK-D3SYS-PM, §§3.3.3–4, 3.3.7).
    latch_status(reasons);
    if (tcereg & locked) {
      latch_status(1U << 19);
      return;
    }
    // AD<31:5> carries the dense longword address, before DMA translation (EK-369AA-OD, Figs. 1-3–5).
    const bool dma = transfer == Transfer::DMARead || transfer == Transfer::DMAWrite;
    fadr = (address_cycle >> 5) & (dma ? ~0U : ~1U);
    const u32 pbs = slot < 9 ? (ioslot >> (slot * 3)) & 7 : 0;
    tcereg = (u32(transfer) << 30) | ((syndrome & 0x7f) << 16) | locked | (pbs << 4) | (slot & 15);
    if (dma)
      tcereg |= (dma_offset & 31) << 8;
    else if (transfer == Transfer::IOWrite)
      tcereg |= ((address_cycle >> 1) & 15) << 24;
  }

  void ResetPCI() override
  {
    bus.set_reset_remaining({});
    reset_remaining_ns = 0;
    status = imr = ioslot = fadr = tcereg = 0;
    tcconfig = config_reset;
    std::fill_n(sgmap, sg_count, 0);
    update_read_lanes();
    update_interrupts();
  }

  u64 ReadMem(int index, u64 address, int dsize) override
  {
    const int reg = index & ~Sparse;
    u64 value;
    switch (reg) {
    case Options:
      io_timeout(address, Transfer::IORead, 0);
      return dsize == 64 ? ~U64(0) : 0xffffffffU;
    case Config:         value = tcconfig; break;
    case FailingAddress: value = fadr; break;
    case Error:          value = tcereg; break;
    case SgMap: {
      const unsigned entry = unsigned(address >> ((index & Sparse) ? 3 : 2));
      value = read_entry(sgmap[entry]);
      if (!(index & Sparse) && dsize == 64)
        value |= u64(read_entry(sgmap[entry + 1])) << 32;
      break;
    }
    case Read:
    case ReadClear:
      // IR<8:0> follow live lines; only the shared IR/IMR status clears on read (EK-D3SYS-PM, §§3.3.6–7).
      if ((index & Sparse) && sync_irq_sources)
        sync_irq_sources();
      value = status | ((index & Sparse) ? (bus.interrupt_lines() & 0x1ff) : imr);
      if (bus.reset_remaining().count())
        value |= 1U << 22; // IR/IMR<22> reports reset in progress without raising an interrupt (EK-D3SYS-PM, §§3.3.6–7).
      if (reg == ReadClear) {
        status = 0;
        update_interrupts();
      }
      break;
    default: value = ioslot; break;
    }
    return (index & Sparse) && dsize == 64 ? value | (value << 32) : value; // Sparse LDQ samples once (EK-D3SYS-PM, Table 76).
  }

  void WriteMem(int index, u64 address, int dsize, u64 data) override
  {
    if (index == Options) {
      const u32 enables = TurboChannel::sparse_write_enables((address & 0x10000000) != 0, dsize, data);
      io_timeout(address, Transfer::IOWrite, enables ^ 0xf); // AD<4:1> mask disabled bytes (EK-369AA-OD, Fig. 1-4).
      return;
    }
    const int reg = index & ~Sparse;
    if (reg == Reset) {
      bus.reset_slots(reset_duration); // Any write resets only the slots, not the host ASICs (EK-D3SYS-PM, §3.3.9).
      return;
    }
    u32 mask = TurboChannel::sparse_write_lanes((index & Sparse) != 0, dsize, data);
    if (reg == SgMap) {
      // Only sparse writes change the map; dense writes select IMR instead (EK-D3SYS-PM, §§3.3.6, 5.1).
      if (index & Sparse) {
        u32& entry = sgmap[address >> 3];
        entry = (entry & ~mask) | (u32(data) & mask & sg_fields);
      } else {
        imr = u32(dsize == 64 ? data >> 32 : data) & 0x3f;
        update_interrupts();
      }
      return;
    }
    if (reg == FailingAddress || reg == Error) {
      // Any write unlocks both registers; their other bits are then unpredictable (EK-D3SYS-PM, §§3.3.3–4).
      if (mask)
        tcereg &= ~locked;
      return;
    }
    if (reg == Config) {
      // S887 compares the full word, including undefined bits outside P<8> and holdoff<4:0> (EK-D3SYS-PM, §§3.3, 3.3.2).
      tcconfig = (tcconfig & ~mask) | (u32(data) & mask);
      return;
    }
    // IOSLOT writes select PBS<26:0> or, at the alternate address, V/MASK<31:27> (EK-D3SYS-PM, §§3.3.1, 9.4.5.2).
    mask &= reg == SlotMode ? 0x07ffffffU : 0xf8000000U;
    ioslot = (ioslot & ~mask) | (u32(data) & mask);
    update_read_lanes();
  }

  void stop_threads() override
  {
    if (!reset_remaining_ns)
      reset_remaining_ns = u32(bus.reset_remaining().count());
    bus.set_reset_remaining({});
  }

  void start_threads() override
  {
    if (reset_remaining_ns) {
      bus.set_reset_remaining(std::chrono::nanoseconds(reset_remaining_ns));
      reset_remaining_ns = 0;
    }
  }

  int RestoreState(FILE* file) override
  {
    if (CSystemComponent::RestoreState(file) || (status & ~status_mask) || (fadr >> 27) || (tcereg & ~0xcf7f1fffU))
      return -1;
    if ((imr & ~0x3fU) || std::chrono::nanoseconds(reset_remaining_ns) > reset_duration)
      return -1;
    for (u32 entry : sgmap)
      if (entry & ~sg_fields)
        return -1;
    update_read_lanes();
    return 0;
  }

  void finalize_restore() noexcept override { update_interrupts(true); }

private:
  void io_timeout(u64 address, Transfer transfer, u32 byte_mask)
  {
    // Unanswered cycles latch IR<27>, FADR and TCEREG and assert IRQ4 (EK-D3SYS-PM, §§3.3.3–4, 3.3.7, 9.4.3).
    const u32 cycle = (dec3000_tc_offset(address) << 3) | (byte_mask << 1);
    latch_error(1U << 27, unsigned(address >> 29), transfer, cycle);
  }

  static bool is_slot_io(u64 address)
  {
    // The TC0 CSRs in slot 6 remain accessible during reset (EK-D3SYS-PM, Table 7, §3.3.9).
    return (address >> 32) == 1 && !(address >= U64(0x1c2000000) && address < U64(0x1c4000000))
      && !(address >= U64(0x1d4000000) && address < U64(0x1d8000000));
  }

  static u32 read_entry(u32 entry)
  {
    // Including F in odd parity inverts P for diagnostic writes (EK-D3SYS-PM, §§5.2–3).
    return entry | ((std::bitset<32>(entry).count() & 1) ? 0 : (1U << 21));
  }

  std::optional<u64> dma_address(unsigned line, u64 address, bool write)
  {
    // IOSLOT selects virtual DMA independently for each device (EK-D3SYS-PM, §§3.3.1, 9.2.1–2).
    if (line >= 9 || !(ioslot & (1U << (line * 3))))
      return address & 0x3fffffff;
    const unsigned shift = (tcconfig & 0x100) ? 9 : 13; // EK-D3SYS-PM, §3.3.2, Fig. 8.
    const u32 entry = sgmap[(address >> shift) & (sg_count - 1)];
    if (!(entry & sg_valid) || (entry & sg_funny)) {
      const u32 reason = (entry & sg_funny) ? (1U << 31) : (1U << 30);
      latch_error(reason, line, write ? Transfer::DMAWrite : Transfer::DMARead, u32(address) << 3);
      return std::nullopt;
    }
    return (u64((entry & sg_ppn) >> 4) << shift) | (address & ((1U << shift) - 1));
  }

  void update_interrupts(bool force = false)
  {
    if (!cSystem->get_cpu_num())
      return;
    // IMR masks option slots only; IOCTL drives IR<7> (EK-D3SYS-PM, §§3.3.6–7, 17.5).
    const bool io = (bus.interrupt_lines() & ~imr) != 0;
    if (force || io != io_irq_asserted) {
      io_irq_asserted = io;
      cSystem->get_cpu(0)->irq_h(3, io, 0);
    }
    const bool error = (status & ~((1U << 22) | (1U << 25))) != 0; // Uncorrected errors (EK-D3SYS-PM, §3.3.7, Table 38).
    if (force || error != error_irq_asserted) {
      error_irq_asserted = error;
      cSystem->get_cpu(0)->irq_h(4, error, 0);
    }
  }

  void update_read_lanes()
  {
    // With V set, each mask bit suppresses one sparse I/O read lane (EK-D3SYS-PM, §§3.3.1, 9.4.5.2).
    bus.set_sparse_read_lanes((ioslot & 0x80000000U) ? ~TurboChannel::enabled_bytes(ioslot >> 27) : 0xffffffffU);
  }

  enum { SlotMode, Config, FailingAddress, Error, SlotMask, Read, ReadClear, SgMap, Reset, Options, Sparse = 0x10 };
  static constexpr std::chrono::milliseconds reset_duration{250};
  static constexpr unsigned sg_count = 32768;
  static constexpr u32 sg_valid = 1U << 23, sg_funny = 1U << 22, sg_ppn = 0x1ffff0;
  static constexpr u32 sg_fields = sg_valid | sg_funny | sg_ppn;
  static constexpr u32 locked = 1U << 7;
  static constexpr u32 status_mask = 0xfff80000U;
  static constexpr u32 config_reset = 0x16; // 8 KiB pages and a DMA holdoff of 22 (EK-D3SYS-PM, §3.3.2).
  TurboChannel& bus;
  std::function<void()> sync_irq_sources;
  u32 sgmap[sg_count]{};
  u32 imr = 0;
  bool io_irq_asserted = false, error_irq_asserted = false;
  u32 status = 0, ioslot = 0, tcconfig = config_reset;
  u32 fadr = 0, tcereg = 0;
  u32 reset_remaining_ns = 0;
};

#endif
