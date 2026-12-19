/* ES40 emulator -- DEC 3000 TURBOchannel Dual SCSI ASIC registers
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
#include "system/Dec3000TCDS.h"
#include <algorithm>

static constexpr u32 cir_offset = 0x40000;
static constexpr u32 sda_offset = 0x41000;
static constexpr u32 buffer_offset = 0xc0000;
static constexpr u32 cir_controls = 0x0000ff0f;

Dec3000TCDS::Dec3000TCDS(CConfigurator* cfg, TurboChannel::Slot connection)
  : CSystemComponent(cfg, &connection.system()), slot(connection)
{
  // Both aliases address TCDS in slot 4 on the 300 or slot 6 on the 400/500 (EK-D3SYS-PM, Tables 5, 31–32).
  slot.map_pair(this, Dense, Sparse, 0, buffer_offset + 0x180);
  save_item(cir, "cir");
  save_item(imer, "imer");
  for (int bus = 0; bus < 2; ++bus) {
    save_item(channel[bus].address, "sda", bus);
    save_item(channel[bus].control, "dic", bus);
    save_item(channel[bus].first, "dud0", bus);
    save_item(channel[bus].last, "dud1", bus);
    save_item(channel[bus].buffer, "buffer", bus);
    save_item(channel[bus].active, "dma_active", bus);
  }
  slot.connect_irq([this] { return interrupt(); });
  slot.connect_reset(*this);
}

bool Dec3000TCDS::interrupt() const
{
  return (cir & imer & 0xffff0000U) != 0; // IMER<31:16> gates the latched CIR reasons (EK-D3SYS-PM, §8.2.2).
}

bool Dec3000TCDS::decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept
{
  if ((dsize != 32 && dsize != 64) || (address & ((index == Sparse || dsize == 64) ? 7 : 3)))
    return false;
  const u64 offset = index == Sparse ? address >> 1 : address;
  const u64 bank_offset = offset & ~u64{0x100};
  return offset == cir_offset || offset == cir_offset + 4 ||
    (bank_offset >= sda_offset && bank_offset < sda_offset + 16) ||
    (!write && offset >= sda_offset + 16 && offset < sda_offset + 0x100) ||
    (bank_offset >= buffer_offset && bank_offset < buffer_offset + 128);
}

u32 Dec3000TCDS::read_word(u32 offset) const
{
  if (offset == cir_offset)
    return cir | 0xf0; // GPI<3:0> are high, including the 25 MHz oscillator strap (EK-D3SYS-PM, §§8.2.1, 8.3).
  if (offset == cir_offset + 4)
    return imer;
  const auto& port = channel[(offset >> 8) & 1];
  offset &= ~0x100U;
  if (offset >= buffer_offset && offset < buffer_offset + sizeof(port.buffer))
    return port.buffer[(offset - buffer_offset) >> 2];
  switch (offset) {
  case sda_offset: return port.address;
  case sda_offset + 4: return port.control;
  case sda_offset + 8: return port.first;
  case sda_offset + 12: return port.last;
  default: return 0; // Choose zero for UNPREDICTABLE reads between the DMA banks (EK-D3SYS-PM, Table 32, §9.1).
  }
}

void Dec3000TCDS::write_word(u32 offset, u32 value, u32 mask)
{
  if (offset == cir_offset) {
    const u32 previous = cir;
    const u32 controls = mask & cir_controls;
    cir = (cir & ~controls) | (value & controls);
    cir &= value | ~mask | 0xffffU; // CIR reasons clear on a zero write (EK-D3SYS-PM, §8.2.1).
    for (unsigned bus = 0; bus < 2; ++bus) {
      if ((previous & ~cir) & (dma_reset_n << bus)) {
        auto& port = channel[bus];
        port.active = false;
        port.control &= 0xff;
        port.first = port.last = 0;
        std::fill_n(port.buffer, 32, 0); // The DMA engine reset clears its buffer (EK-D3SYS-PM, §8.5).
      }
    }
  } else if (offset == cir_offset + 4) {
    imer = (imer & ~mask) | (value & mask);
  } else {
    auto& port = channel[(offset >> 8) & 1];
    offset &= ~0x100U;
    if (offset == sda_offset) {
      port.address = (port.address & ~mask) | (value & mask);
      if (mask) port.active = false;
    } else if (offset == sda_offset + 4) {
      const u32 controls = mask & 0xff; // Only DIC<7:0> is writable (EK-D3SYS-PM, §8.2.4).
      port.control = (port.control & ~controls) | (value & controls);
      if (controls) port.active = false;
    } else if (offset >= buffer_offset && offset < buffer_offset + sizeof(port.buffer))
      port.buffer[(offset - buffer_offset) >> 2] = value; // Diagnostic buffer writes ignore byte enables (EK-D3SYS-PM, §8.5).
  }
}

u64 Dec3000TCDS::ReadMem(int index, u64 address, int dsize)
{
  const u32 offset = u32(index == Sparse ? address >> 1 : address);
  const u32 low = read_word(offset) & (index == Sparse ? slot.sparse_read_lanes() : ~0U);
  const u32 high = dsize == 64 ? (index == Sparse ? low : read_word(offset + 4)) : 0; // EK-D3SYS-PM, Tables 75–76.
  return low | (u64(high) << 32);
}

void Dec3000TCDS::WriteMem(int index, u64 address, int dsize, u64 data)
{
  const bool asserted = interrupt();
  const u32 offset = u32(index == Sparse ? address >> 1 : address);
  const u32 mask = index == Sparse && dsize == 64 ? TurboChannel::enabled_bytes(u32(data >> 32)) : ~0U;
  write_word(offset, u32(data), mask);
  if (index == Dense && dsize == 64)
    write_word(offset + 4, u32(data >> 32), ~0U);
  if (asserted != interrupt())
    slot.irq_changed();
}

void Dec3000TCDS::ResetPCI()
{
  cir = imer = 0;
  for (auto& port : channel)
    port = {};
  slot.irq_changed();
}
