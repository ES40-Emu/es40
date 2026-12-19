/* ES40 emulator -- DEC 3000-300 Pelican IOCTL flash, ESAR, SCC and TOY interfaces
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
#include "system/PelicanIOCTL.h"

static constexpr u32 support_mask = Dec3000IOCTL::common_support_mask | 0x080002bf; // Slow mode, ROM selects, read mask and system-OK LED (§7.3.11).

PelicanIOCTL::PelicanIOCTL(CConfigurator* cfg, TurboChannel::Slot connection)
  : Dec3000IOCTL(cfg, connection)
{
  unsigned fitted = 0;
  const char* console = cfg->get_text_value("jumper.w2", "graphics");
  // W2 selects graphics (1–2), comm (2–3), or the SROM mini-console (3–4) via SIR<15:14> (EK-D3SYS-PM, Table 3, §7.3.12).
  if (!strcasecmp(console, "serial"))
    console_strap = 1U << 15;
  else if (!strcasecmp(console, "srom"))
    console_strap = 1U << 14;
  else if (strcasecmp(console, "graphics"))
    FAILURE(Configuration, "Pelican jumper.w2 must be graphics, serial or srom");
  for (size_t bank = 0; bank < chips.size(); ++bank) {
    const std::string key = "rom.flash" + std::to_string(bank);
    const char* path = cfg->get_text_value(key.c_str(), "");
    if (!*path)
      continue;
    if (++fitted > 3)
      FAILURE(Configuration, "The DEC 3000-300 Pelican supports at most three 256 KiB flash devices");
    chips[bank].emplace(path);
  }

  // Slot 5 maps each dense longword to an even sparse longword (EK-D3SYS-PM, Table 16 and App. A.1).
  tc_slot.map_pair(this, DenseROM, SparseROM, 0, Intel28F020::capacity);
  tc_slot.map_pair(this, DenseCSR, SparseCSR, 0x40000, 0x194);
  save_item(support, "ssr");
  save_item(interrupt_mask, "simr");
  save_item(dma_transmit_pointer[0], "scc.dma_tx_pointer");
  save_item(dma_receive_pointer[0], "scc.dma_rx_pointer");
  save_item(dma_transmit_pointer[1], "printer.dma_tx_pointer");
  register_isdn();
  save_item(dma_interrupts, "scc.dma_interrupts");
  register_lance();
  register_serial();
  register_clock("pelican-toy.rom", DenseTOY, SparseTOY);
}

PelicanIOCTL::~PelicanIOCTL()
{
  stop_threads();
}

std::string PelicanIOCTL::snapshot_identity() const
{
  std::string id = CSystemComponent::snapshot_identity() + ":LK401:DS1287A:SCC0-DMA";
  if (console_strap)
    id += ":W2:" + std::to_string(console_strap);
  id += station_rom_identity();
  for (const auto& chip : chips) {
    id += ':';
    if (chip)
      id += std::to_string(chip->image_hash());
  }
  return id;
}

void PelicanIOCTL::load_firmware(char* system_ram, char* io_ram) const
{
  static constexpr Dec3000Firmware firmware{ "Pelican", "PELI_SYS", 0x889, "PELI_IO " };
  firmware.load(chips[2], chips[0], system_ram, io_ram);
}

unsigned PelicanIOCTL::selected_bank() const noexcept
{
  return ((support >> 8) & 2) | ((support >> 7) & 1);
}

bool PelicanIOCTL::decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept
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
  if (index == DenseCSR || index == SparseCSR)
    return is_common_csr(sparse ? address >> 1 : address);
  if (is_scc(index))
    return (sparse ? address >> 1 : address) < 16;
  if (index == DenseTOY || index == SparseTOY)
    return (sparse ? address >> 1 : address) < 64 * 4;
  return chips[selected_bank()].has_value();
}

u32 PelicanIOCTL::read_register(int index, u32 offset, u32 lanes)
{
  if (index == DenseROM || index == SparseROM)
    return chips[selected_bank()]->read_word(offset, support);
  if (is_esar(index))
    return station_rom[offset >> 2];
  if (is_lance(index))
    return read_lance(offset);
  if (is_isdn(index))
    return read_isdn(offset, lanes);
  if (index == DenseCSR || index == SparseCSR)
    return (offset & 4) ? 0xffffffffU : read_csr(offset);
  if (index == DenseTOY || index == SparseTOY)
    return (lanes & 0xff) ? rtc.read(offset >> 2) : 0; // TOY registers use D<7:0> (EK-D3SYS-PM, §9.5.2.7).
  return read_scc(index, offset, lanes);
}

u64 PelicanIOCTL::ReadMem(int index, u64 address, int dsize)
{
  const bool sparse = is_sparse(index);
  const u32 offset = static_cast<u32>(sparse ? address >> 1 : address);
  // Set bits suppress their sparse read lanes (EK-D3SYS-PM, §7.3.11).
  const u32 lanes = sparse && (support & 0x10) ? ~TurboChannel::enabled_bytes(support) : 0xffffffffU;
  const bool serial = is_scc(index);
  const bool clock = index == DenseTOY || index == SparseTOY;
  const bool sir = (index == DenseCSR || index == SparseCSR) && offset == 0x110;
  const bool codec = is_isdn(index);
  if (serial || clock || is_lance(index) || sir || codec)
    refresh_devices();
  const u32 low = read_register(index, offset, lanes) & lanes;
  u64 value = low;
  if (dsize == 64) {
    // Dense LDQ reads two longwords; sparse LDQ duplicates one (EK-D3SYS-PM, Tables 75–76).
    const u32 high = sparse ? low : read_register(index, offset + 4, lanes);
    value |= u64(high) << 32;
  }
  if (serial || codec)
    tc_slot.irq_changed();
  if (clock) {
    update_clock_irq();
    if (offset == 0x30) // Reading register C acknowledges the clock interrupt (EK-D3SYS-PM, §17.5).
      device_wakeup.notify();
  }
  return value;
}

void PelicanIOCTL::write_register(int index, u32 offset, u32 value, u32 mask)
{
  if (is_isdn(index)) {
    write_isdn(offset, value, mask);
    return;
  }
  if (is_lance(index)) {
    write_lance(offset, value, mask);
    return;
  }
  if (index == DenseCSR || index == SparseCSR) {
    write_csr(offset, value, offset == 0x100 ? mask & support_mask : mask);
    return;
  }
  if (index == DenseTOY || index == SparseTOY) {
    // The TOY port takes byte 0; VMS preserves the sparse LDQ high half on write (EK-D3SYS-PM, §9.5.2.7, Table 76).
    rtc.write(offset >> 2, u8(value));
    return;
  }
  write_scc(index, offset, value, mask);
}

void PelicanIOCTL::WriteMem(int index, u64 address, int dsize, u64 data)
{
  if (index == DenseROM || index == SparseROM)
    return; // W1 in the write-disable position inhibits FEPROM writes (EK-D3SYS-PM, §9.5.2).
  const bool sparse = is_sparse(index);
  const u32 offset = static_cast<u32>(sparse ? address >> 1 : address);
  // Sparse STQ carries byte enables in the high longword (EK-D3SYS-PM, App. A.1).
  const u32 mask = sparse && dsize == 64 ? TurboChannel::enabled_bytes(u32(data >> 32)) : 0xffffffffU;
  refresh_devices();
  write_register(index, offset, u32(data), mask);
  if (!sparse && dsize == 64)
    write_register(index, offset + 4, u32(data >> 32), 0xffffffffU);
  service_scc_dma();
  tc_slot.irq_changed();
  update_clock_irq();
  if (index == DenseTOY || index == SparseTOY)
    device_wakeup.notify();
}

int PelicanIOCTL::RestoreState(FILE* file)
{
  if (Dec3000IOCTL::RestoreState(file) || (dma_interrupts & ~common_dma_interrupts))
    return -1;
  return (support & ~support_mask) ? -1 : 0;
}
