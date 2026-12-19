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

#include "chipset/TurboChannel.h"
#include "emu/SystemComponent.h"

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

// The 400/500 TC0 interface shares slot 6 with TCDS (EK-D3SYS-PM, Tables 7 and 10).
class TC0Registers final : public CSystemComponent
{
public:
  TC0Registers(CConfigurator* cfg, CSystem* system, TurboChannel& tc)
    : CSystemComponent(cfg, system), bus(tc)
  {
    const auto slot = dec3000_tc_slot<6>(bus);
    slot.map_pair(this, SlotMode, SparseSlotMode, 0x2000000, 8); // IOSLOT (EK-D3SYS-PM, Table 10).
    slot.map_pair(this, Config, SparseConfig, 0x2000008, 8); // TCCONFIG (EK-D3SYS-PM, §3.3.2).
    slot.map_pair(this, SlotMask, SparseSlotMask, 0x2000020, 8);
    slot.map_sparse(this, Read, 0x2400000, 8);      // 1.D480.0000 (EK-D3SYS-PM, §3.3.7).
    slot.map_sparse(this, ReadClear, 0x2600000, 8); // 1.D4C0.0000 (EK-D3SYS-PM, Table 12).
    save_item(status, "ir_status");
    save_item(ioslot, "ioslot");
    save_item(tcconfig, "tcconfig");
  }

  bool decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept override
  {
    return address == 0 && (dsize == 32 || dsize == 64) && (!write || (index != Read && index != ReadClear));
  }

  void latch_status(u32 bits) { status |= bits & status_mask; }
  void ResetPCI() override
  {
    status = ioslot = 0;
    tcconfig = config_reset;
    update_read_lanes();
  }

  u64 ReadMem(int index, u64, int dsize) override
  {
    u64 value = (index == Config || index == SparseConfig) ? tcconfig : ioslot;
    if (index == Read || index == ReadClear) {
      // IR<8:0> follow live lines; only IR<31:19> clear on read (EK-D3SYS-PM, §3.3.7, Table 12).
      value = status | (bus.interrupt_lines() & 0x1ff);
      if (index == ReadClear)
        status = 0;
    }
    return is_sparse(index) && dsize == 64 ? value | (value << 32) : value; // Sparse LDQ samples once (EK-D3SYS-PM, Table 76).
  }

  void WriteMem(int index, u64, int dsize, u64 data) override
  {
    u32 mask = is_sparse(index) && dsize == 64 ? TurboChannel::enabled_bytes(u32(data >> 32)) : 0xffffffffU;
    if (index == Config || index == SparseConfig) {
      // S887 compares the full word, including undefined bits outside P<8> and holdoff<4:0> (EK-D3SYS-PM, §§3.3, 3.3.2).
      tcconfig = (tcconfig & ~mask) | (u32(data) & mask);
      return;
    }
    // IOSLOT writes select PBS<26:0> or, at the alternate address, V/MASK<31:27> (EK-D3SYS-PM, §§3.3.1, 9.4.5.2).
    mask &= (index == SlotMode || index == SparseSlotMode) ? 0x07ffffffU : 0xf8000000U;
    ioslot = (ioslot & ~mask) | (u32(data) & mask);
    update_read_lanes();
  }

  int RestoreState(FILE* file) override
  {
    if (CSystemComponent::RestoreState(file) || (status & ~status_mask))
      return -1;
    update_read_lanes();
    return 0;
  }

private:
  static bool is_sparse(int index)
  {
    return index != SlotMode && index != Config && index != SlotMask;
  }

  void update_read_lanes()
  {
    // With V set, each mask bit suppresses one sparse I/O read lane (EK-D3SYS-PM, §§3.3.1, 9.4.5.2).
    bus.set_sparse_read_lanes((ioslot & 0x80000000U) ? ~TurboChannel::enabled_bytes(ioslot >> 27) : 0xffffffffU);
  }

  enum { Read, ReadClear, SlotMode, SparseSlotMode, SlotMask, SparseSlotMask, Config, SparseConfig };
  static constexpr u32 status_mask = 0xfff80000U;
  static constexpr u32 config_reset = 0x16; // 8 KiB pages and a DMA holdoff of 22 (EK-D3SYS-PM, §3.3.2).
  TurboChannel& bus;
  u32 status = 0, ioslot = 0, tcconfig = config_reset;
};

#endif
