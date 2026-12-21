/* ES40 emulator -- DEC 7000/10000 AXP (Ruby) system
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
#include "system/System_ruby.h"
#include "config/Configurator.h"
#include "chipset/DS1287A.h"
#include "CPU/AlphaCPU.h"
#include "emu/coretmpl.h"
#include <bitset>
#include <fstream>

class Ruby::KN7AA final : public CSystemComponent
{
  enum { Flash, Eeprom, Watch, Control, Tags, Node, Memory, Iop, Broadcast };
  std::vector<u8> flash;
  u8 eeprom[8192];
  DS1287A watch{0x06}; // The KN7AA console uses binary, 24-hour time.
  std::chrono::steady_clock::time_point sample = std::chrono::steady_clock::now();
  u8 leds = 0xff, pmask = 0xff, misc = 0xff;
  u32 node[64]{}, memory[0x4200 / 64 + 1]{}, iop[0x2100 / 64 + 1]{};
  u8 irq_levels = 0;
  u8 pending[4]{};
  bool ipi = false;
  u8 interrupt_summary() const
  {
    return (watch.interrupt() ? 0x80 : 0) | (ipi ? 0x40 : 0) |
           (pending[2] ? 0x20 : 0) | (pending[1] ? 8 : 0) |
           (pending[0] ? 4 : 0);
  }

  void update_irqs()
  {
    if (!cSystem->get_cpu_num()) return;
    // LSB 0 shares IRQ0 with both console SCCs. The watch and IPI share IRQ2
    // with LSB 2 (EK-KN7AA-TM, Tables 4-6 and 7-6).
    const u8 intr = interrupt_summary();
    const u8 levels = (pending[3] ? 8 : 0) | ((intr & 0xe0) ? 4 : 0) |
                      ((intr & 8) ? 2 : 0) | ((intr & 7) ? 1 : 0);
    for (int i = 0; i < 4; ++i)
      if ((levels ^ irq_levels) & (1 << i))
        cSystem->get_cpu(0)->irq_h(i, (levels & (1 << i)) != 0, 0);
    irq_levels = levels;
  }

public:
  u64 ram_offset(u64 address) const noexcept
  {
    // The console initially runs in B-cache before enabling the MS7AA,
    // then moves the module to exercise each address line. MADR contains
    // PA<39:25>, of which AW high bits participate (KN7AA Table 9-6).
    const u32 amr = memory[0x2040 / 64];
    if ((amr & 1) && address >= cSystem->linear_ram_size() && address < U64(0x3f0000000)) {
      const unsigned width = (amr >> 5) & 15;
      const u64 mask = (U64(1) << (40 - width)) - 1;
      if (((address ^ (u64(amr) << 8)) & ~mask) == 0)
        return address & mask;
    }
    return address;
  }

  void bus_access(u64 address, bool write, CSystemComponent* source)
  {
    if (!source || !cSystem->get_cpu_num() || source != cSystem->get_cpu(0)) return;
    if (address < U64(0x3f8000000) || address >= U64(0x3fa400000))
      return;
    // Unconfirmed LSB CSR cycle. LBER.NXAE locks the failing command
    // until PALcode clears the error (EK-KN7AA-TM, Tables 9-3 and 9-9).
    if (!(node[0x40 / 64] & 0x1000)) {
      node[0x40 / 64] |= 0x1001;
      const u32 ca = u32(address >> 5) & 0x7ffffe;
      node[0x700 / 64] = ca;
      node[0x740 / 64] = ((write ? 5 : 4) << 3) |
                         ((u32(std::bitset<32>(ca).count() & 1) ^ u32(write)) << 6);
    }
    cSystem->get_cpu(0)->ev4_bus_error(address, write);
    cSystem->get_cpu(0)->irq_h(4, true, 0);
  }

  void service(std::chrono::steady_clock::time_point now)
  {
    if (now > sample) {
      watch.advance(std::chrono::duration_cast<std::chrono::nanoseconds>(now - sample).count());
      sample = now;
    }
    update_irqs();
  }

  KN7AA(CConfigurator* cfg, Ruby* system)
    : CSystemComponent(cfg, system)
  {
    if (const char* path = cfg->get_text_value("rom.grom")) {
      std::ifstream file(path, std::ios::binary);
      if (!file)
        FAILURE(Configuration, std::string("Cannot open Ruby GROM ") + path);
      flash.resize(0xe0000);
      if (!file.read(reinterpret_cast<char*>(flash.data()), flash.size()))
        FAILURE(IO, std::string("Cannot read Ruby GROM ") + path);
      system->RegisterMemory(this, Flash, U64(0x3f0000000), 0x3800000);
    }
    // Gbus byte registers occupy individual 64-byte blocks (EK-KN7AA-TM,
    // Figure 2-3 and Tables 7-1, 7-2). CPU 0 and memory 7 are LSB nodes.
    system->RegisterMemory(this, Eeprom, U64(0x3f3800000), sizeof(eeprom) * 64);
    system->RegisterMemory(this, Watch, U64(0x3f6000000), 64 * 64);
    system->RegisterMemory(this, Control, U64(0x3f7000000), 7 * 64);
    system->RegisterMemory(this, Tags, U64(0x3f7800000), 5 * 64);
    system->RegisterMemory(this, Node, U64(0x3f8000000), sizeof(node) * 16);
    system->RegisterMemory(this, Memory, U64(0x3f9c00000), sizeof(memory) * 16);
    system->RegisterMemory(this, Iop, U64(0x3fa000000), sizeof(iop) * 16);
    system->RegisterMemory(this, Broadcast, U64(0x3fe000000), 128);
    memset(eeprom, 0xff, sizeof(eeprom));
    ResetPCI();
    save_item(eeprom, "eeprom");
    save_item(watch.state.regs, "watch.regs");
    save_item(watch.state.visible, "watch.visible");
    save_item(watch.state.phase_ns, "watch.phase");
    save_item(watch.state.fall_back, "watch.fall_back");
    save_item(leds, "leds");
    save_item(pmask, "pmask");
    save_item(misc, "misc");
    save_item(node, "node");
    save_item(memory, "memory");
    save_item(iop, "iop");
    save_item(irq_levels, "irq_levels");
    save_item(ipi, "ipi");
    save_item(pending, "pending");
  }

  int RestoreState(FILE* file) override
  {
    if (CSystemComponent::RestoreState(file) || !watch.valid_state())
      return -1;
    sample = std::chrono::steady_clock::now();
    return 0;
  }

  void ResetPCI() override
  {
    leds = pmask = misc = 0xff;
    irq_levels = 0;
    ipi = false;
    memset(pending, 0, sizeof(pending));
    watch.set_reset(true);
    watch.set_reset(false);
    sample = std::chrono::steady_clock::now();
    memset(node, 0, sizeof(node));
    memset(memory, 0, sizeof(memory));
    memset(iop, 0, sizeof(iop));
    node[0x80 / 64] = 0x80000000;
    node[0xd00 / 64] = 0x80;
    memory[0] = 0x4000;
    memory[0xc0 / 64] = 3;
    constexpr u32 mcr[] = { 0, 4, 1, 5, 9, 13 };
    memory[0x2000 / 64] = mcr[cSystem->get_memory_bits() - 26];
    // Slot 8 I/O port, no hoses connected. IPCHST and the four LILID
    // queues read zero (IOP Functional Specification, sections 6.3-6.4).
    iop[0] = 0x62000;
  }

  bool decodes_memory_access(int index, u64 address, int size, bool write) const noexcept override
  {
    return (size == 32 || size == 64) && !(address & 63) && (index != Flash || !write);
  }

  u64 ReadMem(int index, u64 address, int) override
  {
    const size_t reg = address >> 6;
    switch (index) {
    case Flash: {
      // The updater places recovery FPROM 4 after the six console banks.
      constexpr unsigned banks[] = {0, 1, 2, 3, 6, 4, 5};
      return flash[banks[reg >> 17] * 0x20000 + (reg & 0x1ffff)];
    }
    case Eeprom: return eeprom[reg];
    case Watch: {
      service(cSystem->device_access_time());
      const u8 value = watch.read(unsigned(reg));
      update_irqs();
      return value;
    }
    case Control:
      switch (address) {
      case 0: return 0x80 | ((misc & 4) << 2) | ((leds & 2) ? 0 : 0x20);
      case 0x40: return leds;
      case 0x80: return pmask;
      case 0xc0: service(cSystem->device_access_time()); return interrupt_summary();
      case 0x100: return 0x38 | ((node[0x80 / 64] >> 28) & 2); // NHALT
      case 0x180: return misc;
      }
      break;
    case Node:
      if (address == 0x40)
        return node[reg] | (node[0xc40 / 64] ? 0x40000 : 0);
      if (address == 0xc80) {
        // Only registered Alpha CPUs have load-locked reservations.
        if (!cSystem->get_cpu_num()) return 0;
        u64 locked;
        const bool valid = static_cast<Ruby*>(cSystem)->cpu_lock_state(0, locked);
        return (valid ? 0x80000000 : 0) | ((locked >> 5) & 0x1ffffffe);
      }
      return node[reg];
    case Memory:
      if (address == 0x40 && (memory[0x2140 / 64] & 0xe30))
        return memory[reg] | 0x40000;
      return memory[reg];
    case Iop:
      if (address >= 0xa00 && address <= 0xac0) {
        auto& count = pending[reg - 0xa00 / 64];
        if (count) --count;
        update_irqs();
      }
      return iop[reg];
    }
    return 0;
  }

  void WriteMem(int index, u64 address, int, u64 data) override
  {
    const size_t reg = address >> 6;
    const u32 value = u32(data);
    switch (index) {
    case Eeprom: eeprom[reg] = u8(value); break;
    case Watch:
      service(cSystem->device_access_time());
      watch.write(unsigned(reg), u8(value));
      update_irqs();
      break;
    case Control:
      switch (address) {
      case 0x40: leds = u8(value); break;
      case 0x80: pmask = u8(value); break;
      case 0xc0:
        if (value & 0x40) ipi = false;
        update_irqs();
        break;
      case 0x180: misc = u8(value | 0xf8); break;
      }
      break;
    case Node:
      if (address >= 0x200 && address <= 0x3c0) {
        node[reg] = value & 0xfffe07ff;
        break;
      }
      if (address >= 0x600 && address <= 0x740) break; // LBESR and LBECR are read-only.
      switch (address) {
      case 0x40: case 0xc40:
        node[reg] &= ~value;
        if (cSystem->get_cpu_num() && !node[0xc40 / 64] && !node[0x40 / 64])
          cSystem->get_cpu(0)->irq_h(4, false, 0);
        break;
      case 0x80: node[reg] = (node[reg] & ~value & 0x90000000) | (value & 0x20000001); break;
      case 0xc80:
        if ((value & 0x80000000) && cSystem->get_cpu_num())
          cSystem->cpu_clear_lock(0);
        break;
      case 0xd00:
        node[reg] = value & 0x7ff;
        break;
      case 0xd40: node[reg] = value & 0x7ffff; break;
      case 0xd80: node[reg] = value & 0x7fffffff; break;
      default: node[reg] = value;
      }
      break;
    case Memory:
      switch (address) {
      case 0: memory[reg] = value; break;
      case 0x40: memory[reg] &= ~value; break;
      case 0x80: memory[reg] = value & 1; break;
      case 0xc0: memory[reg] = (value & 6) | ((value >> 1) & 1); break;
      case 0x2040: memory[reg] = value & 0xfffe07ff; break;
      case 0x2140: case 0x4140: memory[reg] &= ~value; break;
      case 0x21c0:
        memory[reg] = value & 0xb80003ef;
        memory[0x41c0 / 64] = memory[reg] & 0xff;
        break;
      case 0x41c0: memory[reg] = value & 0xef; break;
      case 0x2200: case 0x4200: memory[reg] = value & 0xff; break;
      }
      break;
    case Iop:
      if (address >= 0x200 && address <= 0x3c0)
        iop[reg] = value & 0xfffe07ff;
      else if (address == 0xb00 || address == 0x2040 || address == 0x2080)
        iop[reg] = value;
      break;
    case Broadcast:
      // CPU 0 receives LIOINTR bits 3:0 and LIPINTR bit 0. Reading a
      // corresponding IOP LILID consumes one request (sections 9-16..18).
      if (!address) {
        for (unsigned i = 0; i < 4; ++i)
          if ((value & (1 << i)) && pending[i] < 4) ++pending[i];
      } else if (value & 1) {
        ipi = true;
      }
      update_irqs();
      break;
    }
  }
};

void Ruby::attach_board_devices(CConfigurator* cfg)
{
  module = new KN7AA(cfg, this);
}

void Ruby::bind_board_devices()
{
#if defined(IDB)
  static constexpr bool trace_boot = true;
#else
  static constexpr bool trace_boot = false;
#endif
  // The Gbus is mapped here, before CPU initialization loads an EV4 stream.
  auto* cpu = config()->find_direct_child("cpu0");
  if (!cpu || cpu->get_class_id() != c_ev6v) return;

  const char* path = config()->get_text_value("rom.srom");
  std::ifstream rom(path, std::ios::binary);
  u8 pcache[8192];
  if (!rom) FAILURE(IO, std::string("Cannot open Ruby SROM ") + path);
  if (!rom.read(reinterpret_cast<char*>(pcache), sizeof(pcache)))
    FAILURE(IO, std::string("Cannot read Ruby SROM ") + path);

  // NVAX+ shifts the first serial bit into bit zero and starts fetching
  // at PC zero from the P-cache (EK-KA7AA-TM, sections 5.1.1 and 8.2.1).
  for (auto& byte : pcache)
    byte = bitswap<8>(byte, 0, 1, 2, 3, 4, 5, 6, 7);

  u32 r[16]{}, ipr[256]{};
  auto& pc = r[15];
  auto fetch = [&]() {
    if (pc >= sizeof(pcache))
      FAILURE_1(NotImplemented, "SROM fetch outside P-cache at %08X", pc);
    return pcache[pc++];
  };
  auto immediate = [&](unsigned bytes) {
    u32 value = 0;
    for (unsigned shift = 0; shift < bytes * 8; shift += 8)
      value |= u32(fetch()) << shift;
    return value;
  };

  // BIU_CTL enables the B-cache and forces hits for the data RAM tests.
  // These accesses do not reach main memory, even before tag initialization.
  constexpr u32 cache_bytes = 4u << 20;
  std::vector<u32> cache(cache_bytes / sizeof(u32));
  auto cache_word = [&](u32 address, unsigned bytes) -> u32* {
    if ((ipr[0xa0] & 9) != 9 || address >= cache_bytes || (address & (bytes - 1)))
      FAILURE_1(NotImplemented, "SROM B-cache access at %08X", address);
    return &cache[address >> 2];
  };

  enum : u32 {
    watch_ram = 0xf6000500, whami = 0xf7000000, led_port = 0xf7000040,
    misc_port = 0xf7000180, ltagrw = 0xf7800100, lmode = 0xf8000c00,
    ldiag = 0xf8000d00, ltaga = 0xf8000d40, ltagw = 0xf8000d80
  };
  auto gbus = [](u32 address) { return U64(0x300000000) | address; };
  // Decode once for read-modify-write operands, including CPU CSRs.
  struct Operand { u32* word; u32 port; };
  auto location = [&](unsigned spec, bool write) -> Operand {
    if (spec >= 0x50 && spec < 0x5f) return {&r[spec & 15], 0};
    u32 address;
    if (spec >= 0x60 && spec < 0x6f) address = r[spec & 15];
    else if (spec == 0x9f) address = immediate(4);
    else if (spec >= 0xc0 && spec < 0xcf) address = r[spec & 15] + s16(immediate(2));
    else FAILURE_3(NotImplemented, "SROM %s %02X at %08X",
                   write ? "destination" : "source", spec, pc - 1);
    if (address < cache_bytes) return {cache_word(address, 4), 0};
    switch (address) {
    case whami:
      if (write) break;
      return {nullptr, address};
    case watch_ram: case led_port: case misc_port: case ltagrw:
    case lmode: case ldiag: case ltaga: case ltagw:
      return {nullptr, address};
    }
    FAILURE_2(NotImplemented, "SROM %s %08X", write ? "store to" : "load from", address);
  };
  u32 read_address = 0;
  auto load = [&](Operand src) -> u32 {
    if (src.word) return *src.word;
    read_address = src.port;
    return u32(ReadMem(gbus(src.port), 32, nullptr));
  };
  auto source = [&](unsigned bytes = 4) -> u32 {
    const unsigned spec = fetch();
    if (spec < 0x40) return spec;
    if (spec == 0x8f) return immediate(bytes);
    return load(location(spec, false));
  };
  auto modify = [&]() -> u32& {
    const unsigned spec = fetch();
    if (spec >= 0x50 && spec < 0x5f) return r[spec & 15];
    FAILURE_2(NotImplemented, "SROM modify operand %02X at %08X", spec, pc - 1);
  };
  auto quad = [&]() -> u32* {
    const unsigned spec = fetch();
    if (spec >= 0x50 && spec < 0x5e) return &r[spec & 15];
    if (spec >= 0x60 && spec < 0x6f) return cache_word(r[spec & 15], 8);
    FAILURE_2(NotImplemented, "SROM quadword operand %02X at %08X", spec, pc - 1);
  };
  auto shift = [](u64 bits, int count) -> u64 {
    if (count >= 64) return 0;
    if (count >= 0) return bits << count;
    return u64(s64(bits) >> (count <= -64 ? 63 : -count));
  };

  // With the VIC disabled, VMAR selects the diagnostic row and longword
  // (EK-KA7AA-TM, Tables 2-18 to 2-20).
  enum : u32 { vmar = 0xd0, vtag = 0xd1, vdata = 0xd2 };
  u32 tags[64]{}, data[512]{};
  u32 fill_low = 0, read_high = 0;
  auto processor_register = [&]() -> u32 {
    const u32 index = source();
    if ((index < vmar || index > 0xd3) && index != 0xf8 &&
        index != 0xa0 && index != 0xa1 && index != 0xa4)
      FAILURE_1(NotImplemented, "SROM processor register %08X", index);
    return index;
  };
  auto write_ipr = [&](u32 index, u32 value) {
    const unsigned word = ipr[vmar] >> 2;
    switch (index) {
    case vmar: ipr[vmar] = value & 0x7fc; break;
    case vtag: tags[word >> 3] = value; break;
    case vdata:
      // Writing the high half commits both longwords at the selected address.
      if (word & 1) {
        data[word - 1] = fill_low;
        data[word] = value;
      } else {
        fill_low = value;
      }
      break;
    case 0xa4: ipr[index] &= ~value; break; // BIU_STAT, write one to clear
    default: ipr[index] = value;
    }
  };
  auto read_ipr = [&](u32 index) -> u32 {
    const unsigned word = ipr[vmar] >> 2;
    switch (index) {
    case vmar: return ipr[vmar] & ~4u; // longword select is write-only
    case vtag: return tags[word >> 3] | 0x600;
    case vdata:
      if (word & 1) return read_high;
      read_high = data[word + 1];
      return data[word];
    default: return ipr[index];
    }
  };

  bool zero = false;
  // The 4 MiB sweep and the tag/map tests take about 23 million instructions.
  for (unsigned count = 1; count <= 24000000; ++count) {
    // Both the watch RAM shortcut and the full diagnostics rejoin here.
    if (trace_boot && pc == 0xa6e) {
      printf("%%SYS-I-SROM: PC=%08X R0=%08X R5=%08X R7=%08X R8=%08X "
             "R10=%08X R11=%08X instructions=%u\n",
             pc, r[0], r[5], r[7], r[8], r[10], r[11], count - 1);
    }
    read_address = 0;
    const u32 start = pc;
    const unsigned op = fetch();
    auto store = [&](Operand dst, u32 result) {
      zero = result == 0;
      if (dst.word) {
        *dst.word = result;
        return;
      }
      WriteMem(gbus(dst.port), 32, result, nullptr);
      if (dst.port != led_port) return;
      const auto leds = unsigned(ReadMem(gbus(dst.port), 32, nullptr));
      if (leds != u8(result)) FAILURE(System, "Ruby LED readback mismatch");
      if (trace_boot) {
        printf("%%SYS-I-SROM: PC=%08X LEDs[%08X]=%02X next=%08X instructions=%u\n",
               start, dst.port, leds, pc, count);
      }
    };
    u32 value;
    switch (op) {
    case 0x11: case 0x12: case 0x13: case 0x31: { // BRB, BNEQ, BEQL, BRW
      const s32 displacement = op == 0x31 ? s16(immediate(2)) : s8(fetch());
      if (op == 0x11 || op == 0x31 || (op == 0x12 && !zero) || (op == 0x13 && zero))
        pc += displacement;
      continue;
    }
    case 0x3d: case 0xf1: { // ACBW, ACBL
      const bool word = op == 0x3d;
      const s32 limit = word ? s16(source(2)) : s32(source());
      const s32 step = word ? s16(source(2)) : s32(source());
      auto& index = modify();
      const s16 displacement = s16(immediate(2));
      const u32 sum = index + u32(step);
      const s32 next = word ? s16(sum) : s32(sum);
      index = word ? (index & 0xffff0000) | u16(sum) : sum;
      zero = next == 0;
      if (step < 0 ? next >= limit : next <= limit) pc += displacement;
      continue;
    }
    case 0xc0: case 0xc2: case 0xc8: case 0xca: { // ADDL2, SUBL2, BISL2, BICL2
      const u32 operand = source();
      const auto dst = location(fetch(), true);
      u32 target = load(dst);
      if (op == 0xc0) target += operand;
      else if (op == 0xc2) target -= operand;
      else if (op == 0xc8) target |= operand;
      else target &= ~operand;
      store(dst, target);
      continue;
    }
    case 0x78: { // ASHL
      const int amount = s8(source(1));
      value = u32(shift(u64(s32(source())), amount));
      break;
    }
    case 0x79: case 0x7c: case 0x7d: { // ASHQ, CLRQ, MOVQ
      u64 bits = 0;
      if (op != 0x7c) {
        const int amount = op == 0x79 ? s8(source(1)) : 0;
        const auto* src = quad();
        bits = shift(u64(src[0]) | (u64(src[1]) << 32), amount);
      }
      auto* dst = quad();
      dst[0] = u32(bits);
      dst[1] = u32(bits >> 32);
      zero = bits == 0;
      continue;
    }
    case 0x8a: { // BICB2
      const u32 clear = u8(source(1));
      auto& target = modify();
      target &= ~clear;
      zero = u8(target) == 0;
      continue;
    }
    case 0x89: { // BISB3
      value = source(1);
      value = u8(value | source(1));
      auto& target = modify();
      target = (target & 0xffffff00) | value;
      zero = value == 0;
      continue;
    }
    case 0x9a: value = u8(source(1)); break; // MOVZBL
    case 0xc1: case 0xc5: case 0xc9: case 0xcb: { // ADDL3, MULL3, BISL3, BICL3
      const u32 first = source();
      const u32 second = source();
      if (op == 0xc1) value = first + second;
      else if (op == 0xc5) value = first * second;
      else if (op == 0xc9) value = first | second;
      else value = second & ~first;
      break;
    }
    case 0x91: // CMPB
      value = u8(source(1));
      zero = value == u8(source(1));
      continue;
    case 0xd1: // CMPL
      value = source();
      zero = value == source();
      continue;
    case 0xda: // MTPR
      value = source();
      write_ipr(processor_register(), value);
      continue;
    case 0xdb: value = read_ipr(processor_register()); break; // MFPR
    case 0xd5: zero = source() == 0; continue; // TSTL
    case 0xd6: zero = ++modify() == 0; continue; // INCL
    case 0xd4: value = 0; break; // CLRL
    case 0xd0: value = source(); break; // MOVL
    case 0xd2: value = ~source(); break; // MCOML
    default: FAILURE_2(NotImplemented, "SROM opcode %02X at %08X", op, start);
    }
    const unsigned dest = fetch();
    store(location(dest, true), value);
    if (trace_boot && op == 0xd0 && read_address == watch_ram && dest >= 0x50 && dest < 0x5f)
      printf("%%SYS-I-SROM: PC=%08X watch[%08X]=%02X R%u=%08X next=%08X instructions=%u\n",
             start, read_address, value, dest & 15, r[dest & 15], pc, count);
  }
  FAILURE_1(NotImplemented, "SROM instruction limit at %08X", pc);
}

u64 Ruby::ram_offset(u64 address) const noexcept
{
  return module ? module->ram_offset(address) : address;
}

u64 Ruby::read_unmapped(u64 address, int size, CSystemComponent* source)
{
  module->bus_access(address, false, source);
  if (address < linear_ram_size())
    return dram_read(ram_data(), address, size);
  return CSystem::read_unmapped(address, size, source);
}

void Ruby::write_unmapped(u64 address, int size, u64 data, CSystemComponent* source)
{
  module->bus_access(address, true, source);
  if (address < linear_ram_size())
    cpu_write_ram(address, size, data);
}

int Ruby::service_device_deadlines(std::chrono::steady_clock::time_point now, int budget)
{
  std::lock_guard<std::recursive_mutex> lock(get_device_bus_mutex());
  module->service(now);
  return budget;
}

static unsigned checked_memory_bits(u64 bits)
{
  // Power-of-two sizes within 64 MiB to 3.5 GiB (EK-71XEA-OV, Table 1-1).
  if (bits < 26 || bits > 31)
    FAILURE(Configuration,
            "Ruby memory.bits must be 26 through 31 (64 MiB to 2 GiB)");
  return static_cast<unsigned>(bits);
}

Ruby::Ruby(CConfigurator* cfg)
  : CSystem(cfg, U64(0x3ffffffff),
            checked_memory_bits(cfg->get_num_value("memory.bits", false, 26)))
{
}

CSystem::Ev4SromFormat Ruby::ev4_srom_format(u64 bytes,
                                            size_t stream_bytes) const noexcept
{
  // The serial stream in the Ruby console image is packed MSB first.
  return bytes == stream_bytes ? Ev4SromFormat::MsbFirstDump
                               : Ev4SromFormat::Invalid;
}

void Ruby::ResetMem(unsigned int membits)
{
  CSystem::ResetMem(checked_memory_bits(membits));
}
