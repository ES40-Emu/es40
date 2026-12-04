/* ES40 emulator -- DEC 3000 address ASIC memory configuration registers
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

#ifndef ES40_DEC3000_MCR_H
#define ES40_DEC3000_MCR_H

#include "system/System.h"
#include "emu/SystemComponent.h"
#include <algorithm>
#include <functional>
#include <utility>

template<unsigned Banks>
class Dec3000MCR final : public CSystemComponent
{
public:
  Dec3000MCR(CConfigurator* cfg, CSystem* system, std::function<void()> changed)
    : CSystemComponent(cfg, system), mapping_changed(std::move(changed))
  {
    static_assert(Banks <= 8 && Banks != 0, "MCR number is three bits");
    std::fill_n(registers, Banks, unprogrammed);
    system->RegisterMemory(this, 0, U64(0x1c2200000), Banks << 16); // Dense address ASIC MCR window (EK-D3SYS-PM, Table 10).
    save_item(registers, "mcr");
  }

  bool decodes_memory_access(int, u64 address, int dsize, bool) const noexcept override
  {
    return (dsize == 32 || dsize == 64) && !(address & (dsize / 8 - 1)) && (address >> 16) < Banks;
  }

  u64 ReadMem(int, u64 address, int dsize) override
  {
    const u64 fields = registers[address >> 16] & fields_mask;
    return dsize == 64 ? fields | (fields << 32) : fields; // Both dense longwords select the same MCR (EK-D3SYS-PM, §§4.1.4, 9.1).
  }

  void WriteMem(int, u64 address, int, u64) override
  {
    auto& reg = registers[address >> 16];
    const u16 fields = u16(address) & fields_mask; // PA<15:9> is compare, PA<8:5> is mask; store data is ignored (EK-D3SYS-PM, §4.1.4).
    if (fields != reg) {
      reg = fields;
      mapping_changed();
    }
  }

  u64 translate(u64 offset, u64 bank_bytes, unsigned fitted) const noexcept
  {
    const unsigned page = unsigned(offset >> 23);
    u64 result = ~U64(0);
    for (unsigned bank = 0; bank < Banks && bank < fitted; ++bank) {
      const u16 reg = registers[bank];
      if (reg == unprogrammed || ((page ^ (reg >> 9)) & ~((reg >> 5) & 15U)))
        continue;
      if (result != ~U64(0))
        return ~U64(0); // A legal map selects only one bank (EK-D3SYS-PM, §4.1).
      result = bank * bank_bytes + (offset & (bank_bytes - 1)); // Undersized DRAM wraps within that bank (EK-D3SYS-PM, §4.1.3).
    }
    return result;
  }

  void ResetPCI() override
  {
    std::fill_n(registers, Banks, unprogrammed);
    mapping_changed();
  }

  int RestoreState(FILE* file) override
  {
    if (CSystemComponent::RestoreState(file))
      return -1;
    for (const u16 reg : registers)
      if (reg != unprogrammed && (reg & ~fields_mask))
        return -1;
    return 0;
  }

  void finalize_restore() noexcept override { mapping_changed(); }

private:
  static constexpr u16 fields_mask = 0xffe0;
  static constexpr u16 unprogrammed = 1; // No bank is assumed mapped before firmware programs it (EK-D3SYS-PM, §4.1.2).
  u16 registers[Banks];
  std::function<void()> mapping_changed;
};

#endif
