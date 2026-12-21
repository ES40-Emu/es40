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

static constexpr u32 diagnostic_leds = 0xff; // SSR<7:0> drive the eight rear-panel LEDs (EK-D3SYS-PM, §9.5.2.10).
static constexpr u32 rom_select = 1U << 9; // The 400 uses SSR<9> for flash chip select (EK-D3SYS-PM, §§7.2, 7.3.11).
static constexpr u32 ethernet_controls = 7U << 13; // Port select, loopback and TPIC test (EK-D3SYS-PM, §7.3.11).
static constexpr u32 support_mask = Dec3000IOCTL::common_support_mask | Dec3000IOCTL::printer_dma_enable
  | diagnostic_leds | rom_select | ethernet_controls; // SSR<27> stays clear for 25 MHz operation (EK-D3SYS-PM, §7.3.11).

SandpiperIOCTL::SandpiperIOCTL(CConfigurator* cfg, TurboChannel::Slot slot) : Dec3000IOCTL(cfg, slot)
{
  const char* position = cfg->get_text_value("switch.s3", "up");
  if (!strcasecmp(position, "down"))
    console_strap = 1U << 3; // S3 down selects the SCC1-B alternate console (EK-SNDPR-SV, p. 3–83; EK-D3SYS-PM, §7.3.12).
  else if (strcasecmp(position, "up"))
    FAILURE(Configuration, "Sandpiper switch.s3 must be up or down");
  const char* keys[] = { "rom.flash0", "rom.flash2" };
  for (size_t index = 0; index < chips.size(); ++index) {
    const char* path = cfg->get_text_value(keys[index], "");
    if (*path)
      chips[index].emplace(path);
  }
  // Slot 7 exposes the same chips in dense and sparse space (EK-D3SYS-PM, Tables 7 and 16).
  slot.map_pair(this, DenseROM, SparseROM, 0, Intel28F020::capacity);
  slot.map_pair(this, DenseCSR, SparseCSR, 0x40000, 0x194);
  slot.connect_reset(*this);
  save_item(support, "ssr");
  save_item(interrupt_mask, "simr");
  register_lance();
  save_item(dma_transmit_pointer, "scc.dma_tx_pointer");
  save_item(dma_receive_pointer, "scc.dma_rx_pointer");
  register_isdn();
  save_item(dma_interrupts, "scc.dma_interrupts");
  register_serial();
  register_clock("sandpiper-toy.rom", DenseTOY, SparseTOY);
}

void SandpiperIOCTL::load_firmware(char* system_ram, char* io_ram) const
{
  static constexpr Dec3000Firmware firmware{ "Sandpiper", "SAND_SYS", 0x887, "SAND_IO " };
  firmware.load(chips[1], chips[0], system_ram, io_ram);
}

std::string SandpiperIOCTL::snapshot_identity() const
{
  std::string id = CSystemComponent::snapshot_identity() + ":DS1287A:Z85C30:S3:" + std::to_string(console_strap);
  id += station_rom_identity();
  for (const auto& chip : chips) {
    id += ':';
    if (chip)
      id += std::to_string(chip->image_hash());
  }
  return id;
}

bool SandpiperIOCTL::decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept
{
  if (dsize != 32 && dsize != 64)
    return false;
  const bool sparse = is_sparse(index);
  if (address & ((sparse || dsize == 64) ? 7 : 3))
    return false;
  if (is_esar(index))
    return !write && address < station_rom.size() * (sparse ? 8 : 4);
  if (is_lance(index))
    return lance_selected();
  if (is_isdn(index))
    return true;
  const u64 offset = sparse ? address >> 1 : address;
  if (index == DenseCSR || index == SparseCSR)
    return is_common_csr(offset) || offset == 0x60;
  if (is_scc(index))
    return offset < 16;
  if (index == DenseTOY || index == SparseTOY)
    return offset < sizeof(rtc.state.regs) * 4;
  return (index == DenseROM || index == SparseROM) && selected_rom() && offset < Intel28F020::capacity;
}

u32 SandpiperIOCTL::read_register(int index, u32 offset, u32 lanes)
{
  if (index == DenseROM || index == SparseROM)
    return selected_rom()->read_word(offset, support);
  if (is_esar(index))
    return station_rom[offset >> 2];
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

u64 SandpiperIOCTL::ReadMem(int index, u64 address, int dsize)
{
  const bool sparse = is_sparse(index);
  const u32 offset = static_cast<u32>(sparse ? address >> 1 : address);
  const bool clock = index == DenseTOY || index == SparseTOY;
  const u32 lanes = sparse ? tc_slot.sparse_read_lanes() : 0xffffffffU;
  if (clock && !(lanes & 0xff))
    return 0; // A masked TOY read must not acknowledge register C (EK-D3SYS-PM, §§9.5.2.7, 17.5).
  const bool sir = (index == DenseCSR || index == SparseCSR) && offset == 0x110;
  if (clock || is_scc(index) || is_lance(index) || is_isdn(index) || sir)
    refresh_devices();
  const u32 low = read_register(index, offset, lanes) & lanes;
  u64 value = low;
  if (dsize == 64) {
    // A dense LDQ reads two longwords; a sparse LDQ repeats one (EK-D3SYS-PM, Tables 75–76).
    const u32 high = sparse ? low : read_register(index, offset + 4, lanes);
    value |= u64(high) << 32;
  }
  if (is_scc(index) || is_isdn(index) || sir)
    tc_slot.irq_changed();
  if (clock) {
    update_clock_irq(); // Register C acknowledges IRQ1 (EK-D3SYS-PM, §17.5).
    if (offset == 0x30)
      device_wakeup.notify();
  }
  return value;
}

void SandpiperIOCTL::WriteMem(int index, u64 address, int dsize, u64 data)
{
  if (index == DenseROM || index == SparseROM)
    return; // The ROM update jumper is in the write-protected position (EK-SNDPR-TM, p. 1–12).
  const bool sparse = is_sparse(index);
  const u32 offset = static_cast<u32>(sparse ? address >> 1 : address);
  // Sparse STQ carries byte enables in D<35:32>; 0000 writes all four bytes (EK-D3SYS-PM, App. A.1, Tables 76, 78).
  const u32 enables = sparse && dsize == 64 ? u32(data >> 32) & 0xf : 0;
  const u32 mask = enables ? TurboChannel::enabled_bytes(enables) : 0xffffffffU;
  refresh_devices();
  if (index == DenseTOY || index == SparseTOY) {
    if (mask & 0xff) // The TOY port takes byte 0 (EK-D3SYS-PM, §9.5.2.7).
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
  } else if (offset == 0x100) {
    const u32 previous = support;
    write_csr(offset, u32(data), mask & support_mask);
    if ((previous ^ support) & diagnostic_leds)
      printf("%%SAND-I-LED: %02X\n", static_cast<unsigned>(support & diagnostic_leds));
  } else {
    write_csr(offset, u32(data), mask);
  }
  service_scc_dma();
  tc_slot.irq_changed();
  update_clock_irq();
}

int SandpiperIOCTL::RestoreState(FILE* file)
{
  if (Dec3000IOCTL::RestoreState(file) || (dma_interrupts & ~(common_dma_interrupts | 0x0f000000U)))
    return -1;
  return (support & ~support_mask) ? -1 : 0;
}
