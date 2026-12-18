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
class TC0Interrupt final : public CSystemComponent
{
public:
  TC0Interrupt(CConfigurator* cfg, CSystem* system, TurboChannel& tc)
    : CSystemComponent(cfg, system), bus(tc)
  {
    const auto slot = dec3000_tc_slot<6>(bus);
    slot.map_sparse(this, Read, 0x2400000, 8);      // 1.D480.0000 (EK-D3SYS-PM, §3.3.7).
    slot.map_sparse(this, ReadClear, 0x2600000, 8); // 1.D4C0.0000 (EK-D3SYS-PM, Table 12).
    save_item(status, "ir_status");
  }

  bool decodes_memory_access(int, u64 address, int dsize, bool write) const noexcept override
  {
    return !write && address == 0 && (dsize == 32 || dsize == 64);
  }

  void latch_status(u32 bits) { status |= bits & status_mask; }
  void ResetPCI() override { status = 0; }

  u64 ReadMem(int index, u64, int dsize) override
  {
    // IR<8:0> follow live lines; only IR<31:19> clear on read (EK-D3SYS-PM, §3.3.7, Table 12).
    const u64 value = status | (bus.interrupt_lines() & 0x1ff);
    if (index == ReadClear)
      status = 0;
    return dsize == 64 ? value | (value << 32) : value; // Sparse LDQ samples once (EK-D3SYS-PM, Table 76).
  }

  int RestoreState(FILE* file) override
  {
    if (CSystemComponent::RestoreState(file))
      return -1;
    return (status & ~status_mask) ? -1 : 0;
  }

private:
  enum { Read, ReadClear };
  static constexpr u32 status_mask = 0xfff80000U;
  TurboChannel& bus;
  u32 status = 0;
};

#endif
