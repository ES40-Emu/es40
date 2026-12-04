/* ES40 emulator -- DEC 3000 Models 400/400S IOCTL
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
#include "system/SandpiperIOCTL.h"
#include "system/System_sandpiper.h"

enum SandpiperIOCTLRange { DenseROM, SparseROM, DenseSSR, SparseSSR };
static constexpr u32 rom_controls = 0x07000200; // Byte mode, byte address and chip select (EK-D3SYS-PM, §§7.2, 7.3.11).

SandpiperIOCTL::SandpiperIOCTL(CConfigurator* cfg, Sandpiper* system) : CSystemComponent(cfg, system)
{
  const char* keys[] = { "rom.flash0", "rom.flash2" };
  for (size_t index = 0; index < chips.size(); ++index) {
    const char* path = cfg->get_text_value(keys[index], "");
    if (*path)
      chips[index].emplace(path);
  }
  // Slot 7 exposes the same chips in dense and sparse space (EK-D3SYS-PM, Tables 7 and 16).
  system->RegisterMemory(this, DenseROM, U64(0x1e0000000), Intel28F020::capacity);
  system->RegisterMemory(this, SparseROM, U64(0x1f0000000), Intel28F020::capacity * 2);
  system->RegisterMemory(this, DenseSSR, U64(0x1e0040100), 8);
  system->RegisterMemory(this, SparseSSR, U64(0x1f0080200), 8);
  save_item(support, "ssr");
}

std::string SandpiperIOCTL::snapshot_identity() const
{
  std::string id = CSystemComponent::snapshot_identity();
  for (const auto& chip : chips) {
    id += ':';
    if (chip)
      id += std::to_string(chip->image_hash());
  }
  return id;
}

bool SandpiperIOCTL::decodes_memory_access(int index, u64 address, int dsize, bool) const noexcept
{
  if (dsize != 32 && dsize != 64)
    return false;
  switch (index) {
  case DenseSSR: case SparseSSR:
    return address == 0;
  case DenseROM:
    return selected_rom() && !(address & (dsize / 8 - 1)) && address < Intel28F020::capacity;
  case SparseROM:
    return selected_rom() && !(address & 7) && address < Intel28F020::capacity * 2;
  default:
    return false;
  }
}

u64 SandpiperIOCTL::ReadMem(int index, u64 address, int dsize)
{
  const bool sparse = index == SparseROM || index == SparseSSR;
  const bool rom = index == DenseROM || index == SparseROM;
  const u32 offset = static_cast<u32>(sparse ? address >> 1 : address);
  const u32 low = rom ? selected_rom()->read_word(offset, support) : support;
  if (dsize == 32)
    return low;
  // A dense LDQ reads two longwords; a sparse LDQ repeats one (EK-D3SYS-PM, Tables 75–76).
  const u32 high = sparse ? low : (rom ? selected_rom()->read_word(offset + 4, support) : 0);
  return (u64(high) << 32) | low;
}

void SandpiperIOCTL::WriteMem(int index, u64, int dsize, u64 data)
{
  if (index != DenseSSR && index != SparseSSR)
    return; // The ROM update jumper is in the write-protected position (EK-SNDPR-TM, p. 1–12).
  u32 mask = rom_controls;
  if (index == SparseSSR && dsize == 64) {
    // Sparse STQ carries the four byte enables in its upper longword (EK-D3SYS-PM, App. A.1).
    for (unsigned lane = 0; lane < 4; ++lane)
      if (!(data & (U64(1) << (32 + lane))))
        mask &= ~(0xffU << (lane * 8));
  }
  support = (support & ~mask) | (u32(data) & mask);
}
