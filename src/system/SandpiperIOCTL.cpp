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

enum SandpiperIOCTLRange { DenseROM, SparseROM, DenseSSR, SparseSSR, DenseTOY, SparseTOY };
static constexpr u32 rom_controls = 0x07000200; // Byte mode, byte address and chip select (EK-D3SYS-PM, §§7.2, 7.3.11).
static constexpr u32 support_mask = rom_controls | Dec3000IOCTL::rtc_reset_n;

SandpiperIOCTL::SandpiperIOCTL(CConfigurator* cfg, TurboChannel::Slot slot) : Dec3000IOCTL(cfg, slot)
{
  const char* keys[] = { "rom.flash0", "rom.flash2" };
  for (size_t index = 0; index < chips.size(); ++index) {
    const char* path = cfg->get_text_value(keys[index], "");
    if (*path)
      chips[index].emplace(path);
  }
  // Slot 7 exposes the same chips in dense and sparse space (EK-D3SYS-PM, Tables 7 and 16).
  slot.map_pair(this, DenseROM, SparseROM, 0, Intel28F020::capacity);
  slot.map_dense(this, DenseSSR, 0x40100, 8);
  slot.map_sparse(this, SparseSSR, 0x40100, 8);
  save_item(support, "ssr");
  register_clock("sandpiper-toy.rom", DenseTOY, SparseTOY);
}

std::string SandpiperIOCTL::snapshot_identity() const
{
  std::string id = CSystemComponent::snapshot_identity() + ":DS1287A";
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
  case DenseTOY:
    return !(address & (dsize / 8 - 1)) && address < sizeof(rtc.state.regs) * 4;
  case SparseTOY:
    return !(address & 7) && address < sizeof(rtc.state.regs) * 8;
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
  const bool sparse = index == SparseROM || index == SparseSSR || index == SparseTOY;
  const u32 offset = static_cast<u32>(sparse ? address >> 1 : address);
  u32 low, high = 0;
  if (index == DenseTOY || index == SparseTOY) {
    refresh_devices();
    low = rtc.read(offset >> 2);
    if (!sparse && dsize == 64)
      high = rtc.read((offset >> 2) + 1);
    update_clock_irq(); // Register C acknowledges IRQ1 (EK-D3SYS-PM, §17.5).
  } else if (index == DenseROM || index == SparseROM) {
    low = selected_rom()->read_word(offset, support);
    if (!sparse && dsize == 64)
      high = selected_rom()->read_word(offset + 4, support);
  } else {
    low = support;
  }
  // A dense LDQ reads two longwords; a sparse LDQ repeats one (EK-D3SYS-PM, Tables 75–76).
  return dsize == 64 ? (u64(sparse ? low : high) << 32) | low : low;
}

void SandpiperIOCTL::WriteMem(int index, u64 address, int dsize, u64 data)
{
  if (index == DenseROM || index == SparseROM)
    return; // The ROM update jumper is in the write-protected position (EK-SNDPR-TM, p. 1–12).
  const bool sparse = index == SparseTOY || index == SparseSSR;
  // Sparse STQ carries the four byte enables in its upper longword (EK-D3SYS-PM, App. A.1, Table 76).
  u32 mask = sparse && dsize == 64 ? enabled_bytes(u32(data >> 32)) : 0xffffffffU;
  refresh_devices();
  if (index == DenseTOY || index == SparseTOY) {
    const unsigned reg = unsigned(address >> (sparse ? 3 : 2));
    if (mask & 0xff) // The TOY port takes byte 0 (EK-D3SYS-PM, §9.5.2.7).
      rtc.write(reg, u8(data));
    if (!sparse && dsize == 64)
      rtc.write(reg + 1, u8(data >> 32));
  } else {
    mask &= support_mask;
    support = (support & ~mask) | (u32(data) & mask);
    rtc.set_reset(!(support & rtc_reset_n));
  }
  update_clock_irq();
}

void SandpiperIOCTL::ResetPCI()
{
  support = 0;
  rtc.set_reset(true);
  update_clock_irq();
}

int SandpiperIOCTL::RestoreState(FILE* file)
{
  if (Dec3000IOCTL::RestoreState(file))
    return -1;
  return (support & ~support_mask) ? -1 : 0;
}
