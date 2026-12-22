/* ES40 emulator -- EV4 physical instruction fetch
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
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */
#include "StdAfx.h"
#include "../AlphaCPU.h"
#include "Ev4InstructionFetch.h"
#include "Ev4IPR.h"
#include "config/Configurator.h"
#include <fstream>
#include <vector>

// 21064 I-cache: 256 direct-mapped lines of eight longwords (HRM 2.8.1.1).
static constexpr unsigned line_words = 8;
static constexpr unsigned line_count = 256;
static constexpr unsigned line_bytes = line_words * 4;
static_assert(ICACHE_ENTRIES >= line_count && ICACHE_LINE_SIZE >= line_words);

int Ev4InstructionFetch::find_itb(const CAlphaCPU& cpu, u64 pc)
{
  // ICCSR.ASN tags the I-cache only (21064 HRM 2.3.2, 2.8.1.1).
  for (unsigned i = 0; i < kEv4ItbEntries; ++i) {
    const auto& entry = cpu.state.tb[TB_INDEX_ITB][i];
    if (entry.valid && !((entry.virt ^ pc) & entry.match_mask))
      return i;
  }
  return -1;
}

AlphaInstructionMapping Ev4InstructionFetch::mapping(const CAlphaCPU& cpu, u64 pc, int* itb_slot)
{
  if ((pc & 3) == 1 && !(pc >> 34))
    return {pc & ~U64(3), true, true};
  if (pc & 3)
    return {};
  const auto& mmu = cpu.get_profile().mmu_address;
  const int mode = mmu.access(cpu, ACCESS_EXEC).mode;
  const auto address = mmu.map(cpu, pc, ACCESS_EXEC, mode);
  if (address.kind == AlphaMMUAddressKind::Direct)
    return {address.phys, true, true};
  if (address.kind != AlphaMMUAddressKind::TranslationBuffer)
    return {};
  const int index = find_itb(cpu, pc);
  if (index < 0)
    return {};
  const auto& entry = cpu.state.tb[TB_INDEX_ITB][index];
  if (!entry.access[0][mode])
    return {};
  if (itb_slot)
    *itb_slot = index;
  return {entry.translated_address(pc), entry.asm_bit != 0, true};
}

void Ev4InstructionFetch::note_itb_hit(CAlphaCPU& cpu, int slot)
{
  if (slot < 0)
    return;
  const bool large = unsigned(slot) >= kEv4SmallItbEntries;
  const unsigned index = large ? unsigned(slot) - kEv4SmallItbEntries : unsigned(slot);
  auto& next = cpu.state.ev4_itb_next[large];
  if (index == next) // Skip the last-used entry on replacement (21064 HRM 2.3.2).
    next = (next + 1) & ((large ? kEv4LargeItbEntries : kEv4SmallItbEntries) - 1);
}

void Ev4InstructionFetch::prepare_dispatch(CAlphaCPU& cpu)
{
  if ((cpu.state.pc & 3) || cpu.state.check_int || cpu.state.check_timers)
    return;
  int slot = -1;
  mapping(cpu, cpu.state.pc, &slot);
  note_itb_hit(cpu, slot);
}

static unsigned ev4_cache_index(u64 physical)
{
  return (physical / line_bytes) % line_count;
}

void Ev4InstructionFetch::preload_srom(CAlphaCPU& cpu)
{
  const char* path = cpu.myCfg->get_myParent()->get_text_value("rom.srom");
  if (!path)
    return;
  if (!*path)
    FAILURE(Configuration, "EV4 SROM preload requires rom.srom");
  std::ifstream rom(path, std::ios::binary | std::ios::ate);
  if (!rom)
    FAILURE(Configuration, std::string("Cannot open EV4 SROM: ") + path);

  constexpr unsigned record_bits = 293; // I-cache serial-chain bits per block (21064 HRM 6.5.7).
  u8 image[line_count * record_bits / 8];
  const auto length = rom.tellg();
  using Format = CSystem::Ev4SromFormat;
  const auto format = length < 0 ? Format::Invalid : cpu.cSystem->ev4_srom_format(static_cast<u64>(length), sizeof(image));
  if (format == Format::Invalid)
    FAILURE(Configuration, std::string("Invalid EV4 SROM size for this board: ") + path);
  const size_t size = static_cast<size_t>(std::min<u64>(static_cast<u64>(length), sizeof(image)));
  rom.seekg(0);
  if (format == Format::ParallelPromD0) {
    // Jumper 0 selects D0 of the 64K x 8 EPROM (EK-SNDPR-SV, §2, Fig. 2–1; EK-D3SYS-PM, §1.2).
    std::vector<u8> prom(65536);
    if (!rom.read(reinterpret_cast<char*>(prom.data()), prom.size()))
      FAILURE(Configuration, std::string("Error reading EV4 SROM: ") + path);
    for (size_t index = 0; index < sizeof(image); ++index) {
      u8 value = 0;
      for (unsigned bit = 0; bit < 8; ++bit)
        value |= (prom[(index * 8 + bit) % prom.size()] & 1) << bit;
      image[index] = value;
    }
  } else if (!rom.read(reinterpret_cast<char*>(image), size))
    FAILURE(Configuration, std::string("Error reading EV4 SROM: ") + path);
  const bool msb_first = format == Format::MsbFirstDump;
  const auto loaded_lines = msb_first ? size * 8 / record_bits : line_count;
  if (!msb_first)
    memset(image + size, 0xff, sizeof(image) - size); // The Jensen PROM returns ones after its last bit.

  unsigned bit = 0;
  auto read_bits = [&](unsigned count) {
    u32 value = 0;
    for (unsigned i = 0; i < count; ++i, ++bit) {
      const unsigned shift = msb_first ? 7 - (bit % 8) : bit % 8;
      value |= u32((image[bit / 8] >> shift) & 1) << i;
    }
    return value;
  };
  auto read_word = [&]() {
    const u32 value = read_bits(32);
    return endian_32(value);
  };

  // The serial chain places the tag between the even and odd words (HRM 6.5.7).
  for (unsigned i = 0; i < line_count; ++i) {
    auto& line = cpu.state.icache[i];
    if (i >= loaded_lines) {
      line.valid = false; // No complete cache record remains in the dump.
      continue;
    }
    for (unsigned word = 0; word < line_words; word += 2)
      line.data[word] = read_word();
    line.p_address = (u64(read_bits(21)) << 13) | (i * line_bytes);
    line.asn = read_bits(6);
    line.asm_bit = read_bits(1) != 0;
    line.valid = read_bits(1) != 0;
    for (unsigned word = 1; word < line_words; word += 2)
      line.data[word] = read_word();
    bit += 8; // Branch history.
  }
}

bool Ev4InstructionFetch::cache_hit(const CAlphaCPU& cpu, u64 physical)
{
  const auto& line = cpu.state.icache[ev4_cache_index(physical)];
  if (!line.valid || line.p_address != (physical & ~u64(line_bytes - 1)))
    return false;
  const auto access = cpu.get_profile().mmu_address.access;
  return line.asm_bit || (access && line.asn == (access(cpu, ACCESS_EXEC).asn & 63));
}

int Ev4InstructionFetch::fetch(CAlphaCPU& cpu, u32* instruction)
{
  int slot = -1;
  auto address = mapping(cpu, cpu.state.pc, &slot);
  if (!address.valid) {
    if (cpu.state.pc & 3)
      FAILURE_1(NotImplemented, "Unsupported EV4 instruction fetch at PC %016" PRIx64, cpu.state.pc);
    if (cpu.virt2phys(cpu.state.pc, &address.physical, ACCESS_EXEC, &address.asm_global, 0) != 0)
      return -1;
  }
  note_itb_hit(cpu, slot);

  const u64 physical = address.physical;
  const u64 base = physical & ~u64(line_bytes - 1);
  auto& line = cpu.state.icache[ev4_cache_index(physical)];
  if (!cache_hit(cpu, physical)) {
    u32 words[line_words];
    const u64 backing = cpu.bus_address(base); // One Bcache probe per I-cache fill (21064 HRM 6.4.5).
    // Map the aligned line once. On Ruby each shared RAM probe takes the
    // LSB lock and updates the same P-map entry for all eight words.
    const auto [offset, local] = cpu.cSystem->map_ram(backing, &cpu, CSystem::RamAccess::Read);
    if (local) {
      memcpy(words, local + backing, sizeof(words));
    } else if (offset == backing && offset < cpu.dram_size) {
      memcpy(words, cpu.dram_ptr + offset, sizeof(words));
    } else {
      // Keep individual bus reads for aliases, diagnostic lines and I/O.
      for (unsigned i = 0; i < line_words; ++i) {
        const u32 word = static_cast<u32>(cpu.cSystem->ReadMem(backing + 4 * i, 32, &cpu));
        words[i] = endian_32(word);
      }
    }
#ifdef ES40_JIT
    if (line.valid)
      cpu.jit_flush_blocks();
#endif
    memcpy(line.data, words, sizeof(words));
    line.p_address = base;
    const auto access = cpu.get_profile().mmu_address.access;
    line.asn = access ? (access(cpu, ACCESS_EXEC).asn & 63) : 0;
    line.asm_bit = address.asm_global;
    line.valid = true;
  }

  cpu.state.pc_phys = physical;
#ifdef IDB
  cpu.current_pc_physical = physical;
#endif
  *instruction = endian_32(line.data[(physical - base) / 4]);
  return 0;
}

AlphaInstructionMapping Ev4InstructionFetch::probe(CAlphaCPU& cpu, u64 pc)
{
  auto address = mapping(cpu, pc);
  if (address.valid && cache_hit(cpu, address.physical))
    address.asm_global = cpu.state.icache[ev4_cache_index(address.physical)].asm_bit;
  return address;
}

AlphaInstructionSourceView Ev4InstructionFetch::cached_source(const CAlphaCPU& cpu, u64 pc)
{
  const auto address = mapping(cpu, pc);
  if (!address.valid)
    return {};
  const u64 physical = address.physical;
  const auto& line = cpu.state.icache[ev4_cache_index(physical)];
  if (!cache_hit(cpu, physical))
    return {};
  const unsigned offset = (physical % line_bytes) / 4;
  return {reinterpret_cast<const u8*>(&line.data[offset]), physical, line_words - offset, line.asm_bit};
}

AlphaInstructionSourceView Ev4InstructionFetch::source(CAlphaCPU& cpu, u64 pc)
{
  return cached_source(cpu, pc);
}

bool Ev4InstructionFetch::matches_interpreted(const CAlphaCPU& cpu, u64 pc, u32 count)
{
  // Each compiled native span uses the ITB entry accounted for at dispatch (21064 HRM 2.3.2).
  if (!(pc & 1) && u64(count) * 4 > (ALPHA_BASE_PAGE_MASK + 1) - (pc & ALPHA_BASE_PAGE_MASK))
    return false;
  while (count) {
    const auto view = cached_source(cpu, pc);
    if (!view.contains(1)) return false;
    if (view.contains(count)) return true;
    count -= view.word_count;
    pc += 4 * view.word_count;
  }
  return false;
}

bool Ev4InstructionFetch::can_chain(const CAlphaCPU& cpu, u64 pc)
{
  int slot = -1;
  const auto address = mapping(cpu, pc, &slot);
  return slot < 0 && address.valid && cache_hit(cpu, address.physical);
}

void Ev4InstructionFetch::invalidate(CAlphaCPU& cpu, bool non_global)
{
  for (unsigned i = 0; i < line_count; ++i) {
    auto& line = cpu.state.icache[i];
    if (!non_global || !line.asm_bit)
      line.valid = false;
  }
}
