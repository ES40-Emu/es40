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
#include "system/RubySerial.h"
#include "storage/KDM70.h"
#include "SnapshotFile.h"
#include "chipset/DS1287A.h"
#include "CPU/AlphaCPU.h"
#include "emu/coretmpl.h"
#include <algorithm>
#include <bitset>
#include <filesystem>
#include <fstream>
#include <optional>

class Ruby::KN7AA final : public CSystemComponent
{
  enum { Flash, Eeprom, Watch, Control, Tags, Node, Memory, Iop, Broadcast };
  RubySerial& serial;
  const std::vector<KN7AA*>& modules;
  KN7AA* local = this;
  CAlphaCPU* issuer = nullptr;
  const unsigned slot;
  std::vector<u8> flash;
  u8 eeprom[8192];
  std::string eeprom_path;
  bool eeprom_dirty = false;
  bool restoring = false;
  DS1287A watch{0x06}; // The KN7AA console uses binary, 24-hour time.
  std::chrono::steady_clock::time_point sample = std::chrono::steady_clock::now();
  u8 leds = 0xff, pmask = 0xff, misc = 0xff;
  u32 node[64]{}, memory_bank[0x4200 / 64 + 1]{}, iop[0x2100 / 64 + 1]{};
  decltype(memory_bank)& memory;
  CKDM70* kdm = nullptr;
  u32 lamb[0x60 / 4]{};
  std::bitset<65536> boot_lines;
  std::mutex cache_mutex;
  u32 primary_lines[256]{};
  u32 pmap[256]{}, bmap[65536]{}, bcache[65536]{};

  std::chrono::steady_clock::time_point next_flush{};
  bool reset_clock = false;
  // Save the Ctrl/P latch with IRQ0-3.
  static constexpr u8 ctrl_p_irq = 1 << 5;
  u8 irq_levels = 0;
  u8 pending[4]{};
  bool ipi = false;
  u64 ecc_line = ~U64(0);
  u64 dram_parity_line = ~U64(0);
  u8 dram_syndrome = 0;
  u64 parity_line = ~U64(0);
  u64 map_line = ~U64(0);
  u32 map_error = 0;
  unsigned tag_errors = 0;
  u8 forced_ecc = 0;

  void read_eeprom(const std::string& path)
  {
    std::ifstream image(path, std::ios::binary | std::ios::ate);
    if (!image || image.tellg() != std::streamoff(sizeof(eeprom)))
      FAILURE(Configuration, "Ruby requires an 8 KiB CPU EEPROM image: " + path);
    image.seekg(0);
    if (!image.read(reinterpret_cast<char*>(eeprom), sizeof(eeprom)))
      FAILURE(IO, "Cannot read Ruby EEPROM " + path);
  }

  u8 interrupt_summary() const
  {
    return (watch.interrupt() ? 0x80 : 0) | (ipi ? 0x40 : 0) |
           (pending[2] ? 0x20 : 0) | (pending[1] ? 8 : 0) |
           (pending[0] ? 4 : 0) | serial.interrupts();
  }

  void update_irqs()
  {
    if (cSystem->get_cpu_num() <= int(slot)) return;
    // LSB 0 shares IRQ0 with both console SCCs. The watch and IPI share IRQ2
    // with LSB 2 (EK-KN7AA-TM, Tables 4-6 and 7-6).
    const u8 intr = interrupt_summary();
    const u8 levels = (pending[3] ? 8 : 0) | ((intr & 0xe0) ? 4 : 0) |
                      ((intr & 8) ? 2 : 0) | ((intr & 7) ? 1 : 0);
    for (int i = 0; i < 4; ++i)
      if ((levels ^ irq_levels) & (1 << i))
        cSystem->get_cpu(slot)->irq_h(i, (levels & (1 << i)) != 0, 0);
    irq_levels = (irq_levels & ctrl_p_irq) | levels;
  }

  // FBCP corrupts the outgoing command. FBDP corrupts the data returned
  // by this module. LBECR retains the first failing transaction.
  void csr_parity(u64 address)
  {
    const bool command = (node[0xd00 / 64] & 0x20) != 0;
    const u32 bit = command ? 0x20 : 0x80;
    auto& lber = node[0x40 / 64];
    if (!(lber & 0x10aa)) {
      const u32 ca = 0x400000 | (slot << 17) | u32(address >> 5);
      const u32 parity = u32(std::bitset<32>(ca).count() & 1);
      node[0x700 / 64] = ca;
      node[0x740 / 64] = (command ? 0x20 : 0x8020) | (slot << 11) |
                         ((parity ^ u32(command)) << 6);
    }
    lber |= 0x201 | ((lber & bit) ? bit << 1 : bit);
    if (command) {
      // Every LSB node checks command parity, even on a CSR cycle
      // addressed to the CPU itself.
      auto& receiver = memory[0x40 / 64];
      if (!(receiver & 0x20)) {
        memory[0x700 / 64] = node[0x700 / 64];
        memory[0x740 / 64] = (node[0x740 / 64] & ~0x7800u) | (slot << 7);
      }
      receiver |= (receiver & 0x20) ? 0x41 : 0x21;
      if (cSystem->get_cpu_num())
        cSystem->get_cpu(slot)->ev4_bus_error(U64(0x3f8000000) + slot * 0x400000 + address, false);
    }
    if (cSystem->get_cpu_num()) cSystem->get_cpu(slot)->irq_h(4, true, 0);
  }

  // LTAGA and LTAGW select the location and data. LTagRW strobes the RAMs
  // selected in LDIAG (EK-KN7AA-TM, sections 7.1 and 9.3).
  u32 tag_access(bool write)
  {
    const u32 select = node[0xd00 / 64], addr = node[0xd40 / 64];
    const u32 data = node[0xd80 / 64];
    u32 result = 0;
    auto access = [&](u32& entry, u32 mask) {
      if (write) entry = data & mask;
      result |= entry;
    };
    if (select & 0x100) access(pmap[addr & 255], 0x18003fff);
    if (select & 0x200) access(bmap[(addr >> 1) & 65535], 0x14fff000);
    if (select & 0x400) access(bcache[(addr >> 1) & 65535], 0x73fff000);
    if (write && (select & 0x400)) {
      const u64 index = (addr & 0x1fffe) << 5;
      boot_lines[index >> 6] = (data & 0x70fff000) == 0x50000000;
      // Even parity covers the tag address and the three status bits
      // independently (EK-KN7AA-TM, Table 9-19).
      const bool tag = std::bitset<32>(data & 0x01fff000).count() & 1;
      const bool status = std::bitset<32>(data & 0x72000000).count() & 1;
      if ((data & 0x10000000) && (tag || status)) {
        parity_line = index;
        tag_errors = unsigned(tag) | (unsigned(status) << 1);
      } else if (index == parity_line) {
        parity_line = ~U64(0);
      }
    }
    if (write && (select & 0x300)) {
      const u64 index = (addr & 0x1fffe) << 5;
      if (index == map_line)
        map_line = ~U64(0);
      if ((data & 0x10000000) && (select & 0x200) &&
          (std::bitset<32>(data & 0x14fff000).count() & 1)) {
        map_error = 0x40;
        map_line = index;
      } else if ((data & 0x10000000) && (select & 0x100) &&
                 (std::bitset<32>(data & 0x18003fff).count() & 1)) {
        map_error = 1u << (((addr >> 6) & 2) | (addr & 1));
        map_line = index;
      }
    }
    return result;
  }

  bool map_match(u64 address) const noexcept
  {
    return map_line != ~U64(0) &&
           !((address ^ map_line) & (map_error == 0x40 ? 0x3fffc0 : 0xfc0));
  }

  bool cache_diagnostic(u64 address) const noexcept
  {
    return (address & ~U64(63)) == ecc_line || (address & 0x3fffc0) == parity_line ||
           map_match(address);
  }

  bool diagnostic_line(u64 address) const noexcept
  {
    return address < U64(0x3f0000000) &&
           (cache_diagnostic(address) || (address & ~U64(63)) == dram_parity_line ||
            (memory[0x21c0 / 64] & 0x300));
  }

  void record_map_error(u64 address)
  {
    node[0xc40 / 64] |= map_error;
    node[0x40 / 64] |= 1;
    record_write(address);
    map_line = ~U64(0);
  }

  void record_write(u64 address)
  {
    const u32 ca = u32(address >> 5) & 0x1ffffffe;
    node[0x700 / 64] = ca;
    node[0x740 / 64] = 0x8008 | (slot << 11) | (u32(std::bitset<32>(ca).count() & 1) << 6);
  }

  void record_cache_ecc(u64 address)
  {
    // LEVI checks data unloaded from a shared backup cache line. All
    // four longwords have bad check bits. Record TDE and both the first
    // and subsequent errors (EK-KN7AA-TM, Tables 9-4, 9-7).
    const bool single = forced_ecc == 0x40;
    node[0xc40 / 64] |= single ? 0x80 : 0x100;
    node[0x40 / 64] |= single ? 0x219 : 0x207;
    record_write(address);
    std::fill_n(node + 0x600 / 64, 4, forced_ecc);
    // The receiving MS7AA records the same ECC syndromes as LEVI.
    if ((memory[0x2040 / 64] & 1) && address < cSystem->linear_ram_size()) {
      memory[0x40 / 64] |= node[0x40 / 64] & 0x1f;
      std::copy_n(node + 0x600 / 64, 5, memory + 0x600 / 64);
      // MS7AA records the commander in bits 10:7, LEVI in bits 14:11.
      memory[0x740 / 64] = (node[0x740 / 64] & ~0x7800u) | (slot << 7);
    }
  }

  void cache_ecc(u64 address, bool write)
  {
    // FSBE inverts one check bit per longword, FDBE all seven (Table 9-17).
    if (node[0xd00 / 64] & 0x18) {
      forced_ecc = (node[0xd00 / 64] & 0x10) ? 0x7f : 0x40;
      return;
    }
    if (!forced_ecc) return;
    if (write && (bcache[(address >> 6) & 65535] & 0x20000000)) {
      record_cache_ecc(address);
      const bool single = forced_ecc == 0x40;
      if (!single || (node[0x80 / 64] & 1))
        cSystem->get_cpu(slot)->irq_h(4, true, 0);
      return;
    }
    // An EV4 refill consumes the bad data. A private store replaces it
    // without sending the old data across the LSB.
    if (!write)
      cSystem->get_cpu(slot)->ev4_fill_error(address, forced_ecc | (forced_ecc << 7),
                                          (std::bitset<7>(forced_ecc).count() & 1) != 0);
    forced_ecc = 0;
    ecc_line = ~U64(0);
  }

  void diagnostic_access(u64 address, bool write)
  {
    // MDRA.FCPE/FRPE write bad address parity. The following memory
    // read reports APER and UCER (MS7AA Technical Manual, Tables 7-15, 7-17).
    if (write && (!slot || !private_line(address)) && (memory[0x21c0 / 64] & 0x300)) {
      dram_parity_line = address & ~U64(63);
      dram_syndrome = (memory[0x21c0 / 64] & 0x200) ? 0xfe : 0xfd;
      return;
    }
    if ((address & ~U64(63)) == dram_parity_line) {
      if (write) {
        dram_parity_line = ~U64(0);
      } else {
        // The same address drives both MICs. Each reports the address
        // syndrome and forces all seven outgoing ECC bits per longword.
        memory[0x2140 / 64] |= 0xc0a;
        memory[0x4140 / 64] |= 0xa;
        memory[0x2180 / 64] = memory[0x4180 / 64] = dram_syndrome;
        memory[0x2100 / 64] = u32(address >> 5) & 0x1ffffffe;
        memory[0x40 / 64] |= 0x207;
        node[0x40 / 64] |= 7;
        std::fill_n(memory + 0x600 / 64, 4, 0x7f);
        std::fill_n(node + 0x600 / 64, 4, 0x7f);
        if (cSystem->get_cpu_num()) cSystem->get_cpu(slot)->irq_h(4, true, 0);
      }
      return;
    }
    if (map_match(address) && (write || map_error != 0x40)) {
      record_map_error(address);
      cSystem->get_cpu(slot)->irq_h(4, true, 0);
      if (!write) cSystem->get_cpu(slot)->ev4_bus_error(address, false);
      return;
    }
    if ((address & 0x3fffc0) == parity_line) {
      node[0xc40 / 64] |= tag_errors << 4;
      node[0x40 / 64] |= 1;
      node[0x700 / 64] = u32(address >> 5) & 0x1ffffffe;
      cSystem->get_cpu(slot)->irq_h(4, true, 0);
      cSystem->get_cpu(slot)->ev4_bus_error(address, write, tag_errors);
      parity_line = ~U64(0);
      return;
    }
    if ((address & ~U64(63)) == ecc_line)
      cache_ecc(address, write);
  }

public:
  bool lsb_reset = false;
  std::vector<u32> cache;

  unsigned node_id() const noexcept { return slot; }
  u8 led_register() const noexcept { return leds; }

  void select(KN7AA* cpu, CSystemComponent* source = nullptr)
  {
    // The executing CPU selects the private Gbus. LSB addresses always
    // select the node encoded in the address, independent of the caller.
    local = cpu;
    // Debugger and DMA reads have no CPU issuer.
    auto* owner = int(cpu->slot) < cSystem->get_cpu_num() ? cSystem->get_cpu(cpu->slot) : nullptr;
    cpu->issuer = source == owner ? owner : nullptr;
    serial.select(cpu->serial);
  }

  void seed_secondary(bool run_console)
  {
    if (!run_console) cache.resize(0x400000 / sizeof(u32));
    std::copy_n(modules.front()->eeprom, sizeof(eeprom), eeprom);
    watch.state = modules.front()->watch.state;
    reset_clock = run_console;
  }

  void load_nvram(CConfigurator* cfg, bool run_console)
  {
    const char* toy = cfg->get_text_value("rom.toy", run_console ? "ruby-toy.rom" : "");
    const std::string seed = cfg->get_text_value("rom.eeprom", "");
    const char* file = cfg->get_text_value("rom.eeprom.nvram");
    if (file)
      eeprom_path = file; // An explicit empty path keeps writes in memory only.
    else if (run_console)
      eeprom_path = seed.empty() ? "ruby-eeprom.nvram" : seed + ".nvram";

    if (!eeprom_path.empty()) {
      namespace fs = std::filesystem;
      std::error_code error;
      const auto path = fs::absolute(eeprom_path, error);
      if (error) FAILURE(Configuration, "Cannot resolve Ruby EEPROM path: " + eeprom_path);
      eeprom_path = path.string();
      if (CSnapshotFile::same_file(eeprom_path, seed) ||
          CSnapshotFile::same_file(eeprom_path, cfg->get_text_value("rom.srom", "")) ||
          CSnapshotFile::same_file(eeprom_path, cfg->get_text_value("rom.grom", "")) ||
          CSnapshotFile::same_file(eeprom_path, toy))
        FAILURE(Configuration, "Ruby EEPROM backing must be separate from ROM and watch images");
      const bool saved = fs::exists(path, error);
      if (error) FAILURE(Configuration, "Cannot check Ruby EEPROM image: " + eeprom_path);
      if (saved) read_eeprom(eeprom_path);
    }
    watch.load_battery(toy);
    watch.set_reset(false);
    sample = std::chrono::steady_clock::now();
  }

  void reset_console()
  {
    serial.ResetPCI();
    ResetPCI();
    lsb_reset = false;
  }
  bool has_grom() const noexcept { return !modules.front()->flash.empty(); }
  bool begin_console()
  {
    // IDB runs the console before normal device initialization.
    reset_clock = true;
    if (slot) return modules.front()->serial.listening();
    if (!serial.listening()) serial.init();
    return serial.listening();
  }

  u32 probe_tag(u32 address) const noexcept
  {
    // Convert the 4 MB module's LTAGW layout to BC_TAG. TAG_MATCH
    // compares the address bits independently of the valid bit.
    // EK-KA7AA-TM, Tables 7-18 and 2-53.
    const u32 entry = bcache[(address >> 6) & 65535];
    const u32 tag = entry & 0x00fff000;
    return (tag << 10) | ((entry & 0x01000000) >> 8) |
           ((entry & 0x02000000) >> 10) | ((entry & 0x20000000) >> 15) |
           ((entry & 0x40000000) >> 17) | ((entry & 0x10000000) >> 16) |
           (tag == ((address >> 22) << 12) ? 0x800 : 0);
  }

  bool console_ram(u64 address) const noexcept
  {
    const u32 amr = memory[0x2040 / 64];
    const unsigned width = (amr >> 5) & 15;
    const u64 mask = (U64(1) << (40 - width)) - 1;
    return !isolated() && (amr & 1) && (address & mask) < cSystem->linear_ram_size() &&
           !((address ^ (u64(amr) << 8)) & ~mask);
  }

  void console_writeback(u64 base, const u32* line)
  {
    // The same MDRA parity injection is used by both CPU paths.
    if ((memory[0x21c0 / 64] & 0x300) || base == dram_parity_line)
      diagnostic_access(base, true);
    for (unsigned i = 0; i < 16; ++i)
      cSystem->WriteMem(base + 4 * i, 32, line[i], nullptr);
  }

  bool shares_line(const KN7AA* peer, u32 address) const noexcept
  {
    if (peer == this || peer->isolated()) return false;
    const u32 entry = peer->bcache[(address >> 6) & 65535];
    const u32 tag = (address >> 22) << 12;
    return (entry & 0x10fff000) == (0x10000000 | tag);
  }

  bool console_refill(u32 address, u32* line)
  {
    // Evict dirty data before replacing the tag in this 4 MB cache.
    if (!console_ram(address)) return false;
    auto& entry = bcache[(address >> 6) & 65535];
    if ((entry & 0x50000000) == 0x50000000) {
      const u64 old = (u64(entry & 0x00fff000) << 10) | (address & 0x3fffc0);
      if (!console_ram(old)) return false;
      // A shared store becomes dirty and exclusive until its broadcast.
      // A second operand can evict it before the instruction completes.
      if (!(entry & 0x20000000) && modules.size() > 1)
        finish_broadcast(u32(old));
      else
        console_writeback(old, line);
    }
    const u32 base = address & ~63u;
    if (auto* owner = fill_tag(address)) {
      std::copy_n(owner->cache.data() + ((base & 0x3fffc0) >> 2), 16, line);
      return true;
    }
    if (base == dram_parity_line) diagnostic_access(base, false);
    for (unsigned i = 0; i < 16; ++i)
      line[i] = u32(cSystem->ReadMem(base + 4 * i, 32, nullptr));
    return true;
  }

  KN7AA* fill_tag(u32 address)
  {
    auto& entry = bcache[(address >> 6) & 65535];
    // A dirty owner takes precedence over clean readers and retains
    // writeback responsibility as more nodes share the line (Table 3-4).
    KN7AA* owner = nullptr;
    for (auto* peer : modules) {
      if (!shares_line(peer, address)) continue;
      auto& other = peer->bcache[(address >> 6) & 65535];
      const bool dirty = (other & 0x40000000) != 0;
      if (!owner || dirty) owner = peer;
      entry = (other & 0x01fff000) | 0x30000000;
      other = entry | (dirty ? 0x42000000 : 0);
    }
    if (owner) return owner;
    const u32 tag = (address >> 22) << 12;
    entry = 0x12000000 | tag | ((std::bitset<32>(tag).count() & 1) ? 0x01000000 : 0);
    return nullptr;
  }

  bool bcache_hit(u32 address, bool write, std::vector<u32>* broadcasts)
  {
    auto& entry = bcache[(address >> 6) & 65535];
    const u32 tag = (address >> 22) << 12;
    if ((entry & 0x10fff000) != (0x10000000 | tag)) return false;
    if (modules.size() > 1 && !write && !isolated())
      primary_lines[(address >> 5) & 255] = address & ~31u;
    if (write && (address & ~15u) == ecc_line && !(entry & 0x20000000) &&
        !(node[0xd00 / 64] & 0x18))
      forced_ecc = 0;
    if (!write || (entry & 0x60000000) == 0x40000000) return true;
    // The data for a broadcast write arrives after operand decoding.
    if (entry & 0x20000000) {
      if (!broadcasts) return false;
      if (console_ram(address)) broadcasts->push_back(address & ~63u);
    }
    if ((entry & 0x20000000) && map_match(address))
      record_map_error(address);
    if ((entry & 0x20000000) && (address & ~63u) == ecc_line) {
      // LDIAG injects the error on fill. The next shared write sends
      // the affected data back through LEVI (EK-KA7AA-TM, section 9.8).
      if (node[0xd00 / 64] & 0x18)
        forced_ecc = (node[0xd00 / 64] & 0x10) ? 0x7f : 0x40;
      else if (forced_ecc && (forced_ecc != 0x40 || (node[0x80 / 64] & 1)))
        record_cache_ecc(address);
    }
    entry = (entry & 0x01fff000) | 0x50000000;
    return true;
  }

  void finish_broadcast(u32 base)
  {
    const unsigned index = (base & 0x3fffc0) >> 2;
    auto& entry = bcache[index >> 4];
    const u32 tag = (base >> 22) << 12;
    if ((entry & 0x70fff000) != (0x50000000 | tag)) return; // Evicted or already sent.
    console_writeback(base, cache.data() + index);
    if (modules.size() == 1 || isolated()) return;
    broadcast_tag(base, true);
  }

  void broadcast_tag(u32 base, bool copy_data)
  {
    const unsigned index = (base & 0x3fffc0) >> 2;
    auto& entry = bcache[index >> 4];
    bool shared = false;
    for (auto* peer : modules) {
      if (!shares_line(peer, base)) continue;
      auto& other = peer->bcache[index >> 4];
      // LMODE.WMODE selects invalidate, update, or a P-map lookup.
      // Either 32-byte P-cache block can keep the 64-byte line shared.
      const unsigned mode = (peer->node[0xc00 / 64] >> 2) & 3;
      const unsigned p = (base >> 5) & 255;
      const bool hit = peer->primary_lines[p] == base || peer->primary_lines[p + 1] == base + 32;
      if (mode == 1 || (mode == 0 && !hit)) {
        other = 0;
        continue;
      }
      if (copy_data) std::copy_n(cache.data() + index, 16, peer->cache.data() + index);
      other = (entry & 0x01fff000) | 0x30000000;
      shared = true;
    }
    entry = (entry & 0x01fff000) | (shared ? 0x30000000 : 0x12000000);
  }

  bool console_map_fault(u32 address)
  {
    if (map_error == 0x40 || !map_match(address) || bcache_hit(address, false, nullptr))
      return false;
    record_map_error(address);
    return true;
  }

  unsigned console_tag_error(u32 address) const noexcept
  {
    return (address & ~63u) == parity_line ? tag_errors : 0;
  }

  u8 console_fill(u32 address)
  {
    if ((address & ~63u) != ecc_line || !forced_ecc) return 0;
    // A retry of an uncorrectable read faults again until the line
    // is rewritten. A corrected fill supplies clean data to the CPU.
    if (forced_ecc != 0x40) return forced_ecc;
    const u8 syndrome = forced_ecc;
    forced_ecc = 0;
    ecc_line = ~U64(0);
    return syndrome;
  }

  bool isolated() const noexcept { return (node[0xd00 / 64] & 0x80) != 0; }
  bool command_parity() const noexcept { return (node[0xd00 / 64] & 0x20) != 0; }

  void attach_xmi(CKDM70* controller)
  {
    kdm = controller;
    iop[0x20c0 / 64] = 6; // IPCHST hose 0 powered and cabled.
    memset(lamb, 0, sizeof(lamb));
    lamb[0] = 0x0104102a; // DWLMA
    lamb[1] = 0x202;
    lamb[0x2c / 4] = 0x7000000f;
    kdm->reset();
  }

  void xmi_interrupt(u32 levels, u32 vector)
  {
    levels &= iop[0xb00 / 64]; // LCPUMASK
    for (unsigned i = 0; i < 4; ++i) {
      if (!(levels & (1u << i))) continue;
      auto& id = iop[0xa00 / 64 + i];
      if (id) continue; // One outstanding request per hose and level.
      id = vector & 0xffff;
      if (pending[i] < 4) ++pending[i];
    }
    update_irqs();
  }

  bool xmi_access(u32 command, u32 address, u32& data, const CKDM70::Dma& dma)
  {
    // The hose ID request precedes the first XMI CSR cycle.
    if (command == 0x40000000) {
      data = lamb[0];
      return true;
    }
    const bool write = (command & 0xff) == 7;
    if (address & 3) return false;
    const u32 base = address & ~0x7ffffu;
    u32 offset = address & 0x7ffff;
    auto& xber = lamb[1];
    auto signal = [&](u32 mask) {
      if (lamb[0x44 / 4] & mask) xmi_interrupt(8, lamb[0x48 / 4]);
    };
    auto bus_error = [&](u32 bits) {
      // XFADR retains the first failure until software acknowledges XBER.
      if (!(xber & 0x80000000)) lamb[2] = address;
      xber |= 0x80000000 | bits;
      signal(bits);
      return false;
    };
    auto& diag = lamb[0x40 / 4];
    auto& error = lamb[0x4c / 4];
    if (diag & 0x80000) {
      // Inject a parity fault on the next mailbox transfer.
      diag &= ~0x80000u;
      error |= 0x4000;
      return false;
    }
    if (!write && command != 1) {
      error |= 0x2000; // Illegal mailbox command
      signal(0x10);
      return false;
    }
    if ((diag & 0x800000) && base != 0x60000000) {
      // DWLMA DMA loopback. The first returned longword is visible in LGPR.
      const u32 ram = address & 0x1ffffffc;
      constexpr unsigned lengths[] = {8, 1, 2, 4};
      for (unsigned i = 0; i < lengths[(diag >> 26) & 3]; ++i) {
        u32 word = data;
        if (!dma.access(ram + 4 * i, word, write)) return bus_error(0xa000);
        if (!write && !i) lamb[0x50 / 4] = data = word;
      }
      return true;
    }
    if (base == 0x61a00000) { // Slot 4
      const bool ok = write ? kdm->write(offset, data, dma) : kdm->read(offset, data, dma);
      if (const u32 irq = kdm->take_interrupt()) xmi_interrupt(irq >> 16, irq);
      return ok;
    }

    // The DWLMA responds at its node-private address and XMI slot 8.
    if ((base != 0x60000000 && base != 0x61c00000) || offset >= 0x80)
      return bus_error(0xa000); // CNAK, transaction timeout
    if (base == 0x61c00000 && (diag & 0x600000)) {
      constexpr u32 faults[] = {0, 0x80000, 0x220000, 0x10000};
      return bus_error(faults[(diag >> 21) & 3]);
    }
    offset &= ~0x20u; // CSR repeats within each 64-byte block.
    u32& reg = lamb[offset / 4];
    if (!write) {
      data = reg;
      if (offset == 4 && error) data |= 0x1000; // XBER.NSES
      if (offset == 0x40) {
        data |= 8u << 28; // LDIAG node ID
        if ((reg & 0x1400) == 0x400) data |= 1u << 25;
      }
      if (offset == 0x10) data = 3; // Idle serial EEPROM bus
    } else if (offset == 4) {
      reg &= ~(data & 0x7fffe400);
      if (!(reg & 0x7fffe400)) reg &= ~0x80000000u;
      reg = (reg & ~6u) | (data & 6);
    } else if (offset == 0x40) {
      diag = data & 0x0cff7f00;
      if (data & 0x20000) {
        iop[0x2000 / 64] |= 0x1000; // Hose 0 parity error
        diag &= ~0xa0000u;
      }
    } else if (offset == 0x48) {
      reg = data & 0xfffc;
    } else if (offset == 0x4c) {
      reg &= ~data;
    } else if (offset >= 0x40) {
      reg = data;
    }
    return true;
  }

  bool console_mailbox(u32* line, const CKDM70::Dma& dma)
  {
    auto& lber = iop[0x40 / 64];
    if (!line) {
      lber |= 0x1001; // NXAE on the IOP's fetch, after accepting LMBPR.
      if (cSystem->get_cpu_num()) cSystem->get_cpu(local->slot)->irq_h(4, true, 0);
      return false;
    }
    // IPCDR.FRC_CMD_PE corrupts the mailbox fetch command. All LSB
    // nodes see CPE (then CPE2), but only the transmitter records TDE.
    const u32 diag = iop[0x2100 / 64];
    if (diag & 0x2000) {
      auto parity = [](u32& status) { status |= (status & 0x20) ? 0x41 : 0x21; };
      parity(lber);
      parity(memory[0x40 / 64]);
      parity(local->node[0x40 / 64]);
      lber |= 0x200;
      if (cSystem->get_cpu_num()) cSystem->get_cpu(local->slot)->irq_h(4, true, 0);
      return false;
    }
    if (!(diag & 0xc00)) {
      u32 data = line[4];
      const bool ok = kdm && !(line[1] & 0x30000) && !(line[3] & ~0x08000000u) &&
                      xmi_access(line[0], line[2], data, dma);
      line[8] = ok ? data : 0;
      line[9] = 0;
      line[10] = ok ? 1 : 3; // DON, ERR for an unpopulated slot.
      line[11] = 0;
      return true;
    }
    // In hose loopback the first four longwords replace the normal
    // completion status, including DON (IOP spec, section 9.6.1).
    if (!(diag & 0x800) || (diag & 0x400))
      FAILURE_2(NotImplemented, "IOP mailbox IPCDR=%08X command=%08X", diag, line[0]);
    if ((diag & 15) || (line[0] & 0x80000000)) {
      // A failed packet never returns status. MBX_TIP remains set for
      // the selected hose until software clears it (Tables 6-16, 9-4).
      const u32 hose = 1u << ((line[1] >> 16) & 3);
      u32 error = hose;
      if (diag & 15) {
        error |= 1u << 19; // Down Vortex
      } else {
        if (line[0] & 0x78) error |= 1u << 18; // Up Vortex
        if (line[0] & 6) error |= hose << 8;   // Hose packet
        if (line[0] & 1) error |= hose << 12;  // Hose parity
      }
      auto& nse = iop[0x2000 / 64];
      // Post one IPL 17 request to CPU 0 on the first enabled error.
      // Clearing all IPCNSE errors rearms it (IOP spec, section 9.7).
      if ((nse & 0x801ffff0) == 0x80000000 && (error & 0x1ffff0) &&
          (iop[0xb00 / 64] & 8)) {
        iop[0xac0 / 64] = iop[0x2040 / 64] & 0xffff;
        if (pending[3] < 4) ++pending[3];
        update_irqs();
      }
      nse |= error;
      return false;
    }
    std::copy_n(line, 4, line + 8);
    return true;
  }

  void post_mailbox(u64 address)
  {
    // LMBPR holds PA<37:6>. Keep the full pointer until the bounds check
    // so an absent memory bank cannot alias low RAM (IOP Table 6-14).
    const CKDM70::Dma dma{[this](u32 pa, u32& word, bool write) {
      if ((pa & 3) || pa >= cSystem->linear_ram_size() || !console_ram(pa)) return false;
      if (write) cSystem->cpu_write_ram(pa, 32, word);
      else word = u32(dram_read(cSystem->ram_data(), pa, 32));
      return true;
    }};
    u32 mailbox[16];
    const bool valid = !(address & 63) && address < cSystem->linear_ram_size() && console_ram(address);
    if (valid) memcpy(mailbox, cSystem->ram_data() + address, sizeof(mailbox));
    if (!console_mailbox(valid ? mailbox : nullptr, dma)) return;
    // Publish the response before the longword containing DON.
    for (unsigned i : {8u, 9u, 11u, 10u})
      cSystem->cpu_write_ram(address + i * 4, 32, mailbox[i]);
  }

  unsigned console_irq() const noexcept
  {
    // LIOINTR levels 3..0 map to IPL 23..20. An IPI shares level 2.
    if (pending[3]) return 0x17;
    if (pending[2] || ipi) return 0x16;
    // The console's SCB D4 handler services both SCCs and LSB level 1.
    if (pending[1] || serial.interrupts()) return 0x15;
    return pending[0] ? 0x14 : 0;
  }

  bool console_hard_error() const noexcept
  {
    // A forced CA or CNF error is visible to every node (IOP Table 6-20).
    constexpr u32 cae = 1u << 13, cnfe = 1u << 11;
    return (node[0xc40 / 64] & 0x1cf) || (node[0x40 / 64] & (cae | cnfe | 0xa4));
  }

  // The boot CPU uses the existing RAM backing. Other nodes run from
  // private B-cache at the same low addresses. After LDIAG isolation
  // ends, only valid, dirty, exclusive lines with tag zero stay private.
  bool private_line(u64 address) const noexcept
  {
    return address < 0x400000 && (isolated() || boot_lines[address >> 6]);
  }

  bool cache_hit(u64 address)
  {
    // Tags are programmed on the issuing CPU's private Gbus. Only LDIAG
    // can change this mapping through a remote LSB register write.
    if (address >= 0x400000) return false;
    std::lock_guard<std::mutex> lock(cache_mutex);
    return private_line(address) && !cache_diagnostic(address);
  }

  // Shared DRAM already contains the data. Maintain the LEVI tag and
  // P-map state visible through the diagnostic port on each bus cycle.
  void snoop_ram(u32 address, bool write)
  {
    auto& entry = bcache[(address >> 6) & 65535];
    const u32 tag = (address >> 22) << 12;
    if ((entry & 0x10fff000) != (0x10000000 | tag)) fill_tag(address);
    if (!write)
      primary_lines[(address >> 5) & 255] = address & ~31u;
    else if (entry & 0x20000000)
      broadcast_tag(address & ~63u, false);
    else
      entry = (entry & 0x01fff000) | 0x50000000;
  }

  u64 ram_offset(u64 address) const noexcept
  {
    if (diagnostic_line(address)) return ~U64(0);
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
    if (!source || int(slot) >= cSystem->get_cpu_num() || source != cSystem->get_cpu(slot)) return;
    if (diagnostic_line(address)) {
      diagnostic_access(address, write);
      return;
    }
    if (address < U64(0x3f8000000) || address >= U64(0x3fa400000))
      return;
    latch_nxae(address, write);
    cSystem->get_cpu(slot)->ev4_bus_error(address, write);
    cSystem->get_cpu(slot)->irq_h(4, true, 0);
  }

  void latch_nxae(u64 address, bool write)
  {
    // Unconfirmed LSB CSR cycle. LBER.NXAE locks the failing command
    // until software clears the error (EK-KN7AA-TM, Tables 9-3 and 9-9).
    if (!(node[0x40 / 64] & 0x1000)) {
      node[0x40 / 64] |= 0x1001;
      const u32 ca = u32(address >> 5) & 0x7ffffe;
      node[0x700 / 64] = ca;
      node[0x740 / 64] = ((write ? 5 : 4) << 3) | (slot << 11) |
                         ((u32(std::bitset<32>(ca).count() & 1) ^ u32(write)) << 6);
    }
  }

  bool nhalt() const { return (node[0x80 / 64] & 0x20000000) != 0; }
  bool ctrl_p_enabled() const { return (pmask & 0xf) == 9; } // UART0A, HALT_EN and PHALT_EN.

  // Ctrl/P and LCNR.NHALT share IRQ5 (KN7AA, Table 4-6).
  void update_halt()
  {
    if (int(slot) >= cSystem->get_cpu_num()) return;
    const bool halt = nhalt() || ((irq_levels & ctrl_p_irq) && (pmask & 8));
    cSystem->get_cpu(slot)->irq_h(5, (pmask & 1) && halt, 0);
  }

  HaltState halt_state() const
  {
    if (!serial.listening()) return HaltState::Unsupported;
    if (nhalt() || (irq_levels & ctrl_p_irq)) return HaltState::Asserted;
    return ctrl_p_enabled() ? HaltState::Ready : HaltState::Masked;
  }

  bool latch_ctrl_p()
  {
    if (!ctrl_p_enabled() || (irq_levels & ctrl_p_irq)) return false;
    irq_levels |= ctrl_p_irq;
    update_halt();
    return true;
  }

  // The primary owns the console and battery files.
  bool poll_console()
  {
    if (slot) return false;
    const auto now = std::chrono::steady_clock::now();
    if (now >= next_flush) {
      next_flush = now + std::chrono::seconds(1);
      flush_storage();
    }
    return serial.poll_console([this] { return latch_ctrl_p(); });
  }

  void check_state() override { poll_console(); }

  // Before the normal device loop starts, TODR and the battery-backed
  // clock must advance together, including while the console polls LSB_BAD.
  bool tick_console()
  {
    watch.advance(10000000); // one 100 Hz tick, in nanoseconds
    return poll_console();
  }

  void service(std::chrono::steady_clock::time_point now)
  {
    if (!reset_clock && now > sample) {
      watch.advance(std::chrono::duration_cast<std::chrono::nanoseconds>(now - sample).count());
      sample = now;
    }
    update_irqs();
  }

  KN7AA(CConfigurator* cfg, Ruby* system, RubySerial& uart, KN7AA* primary = nullptr)
    : CSystemComponent(cfg, system), serial(uart), modules(system->modules),
      slot(unsigned(modules.size())),
      memory(*(primary ? &primary->memory : &memory_bank))
  {
    system->RegisterMemory(this, Node, U64(0x3f8000000) + slot * 0x400000, sizeof(node) * 16);
    if (primary) {
      ResetPCI();
      return;
    }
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
    system->RegisterMemory(this, Memory, U64(0x3f9c00000), sizeof(memory) * 16);
    system->RegisterMemory(this, Iop, U64(0x3fa000000), sizeof(iop) * 16);
    system->RegisterMemory(this, Broadcast, U64(0x3fe000000), 128);
    // Start erased or with the supplied seed. Never write back to this image.
    memset(eeprom, 0xff, sizeof(eeprom));
    if (const char* path = cfg->get_text_value("rom.eeprom")) read_eeprom(path);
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
    save_item(lamb, "lamb");
    save_item(pmap, "pmap");
    save_item(bmap, "bmap");
    save_item(bcache, "bcache");
    save_item(irq_levels, "irq_levels");
    save_item(ipi, "ipi");
    save_item(pending, "pending");
    save_item(ecc_line, "ecc_line");
    save_item(forced_ecc, "forced_ecc");
    save_item(parity_line, "parity_line");
    save_item(tag_errors, "tag_errors");
    save_item(map_line, "map_line");
    save_item(map_error, "map_error");
    save_item(dram_parity_line, "dram_parity_line");
    save_item(dram_syndrome, "dram_syndrome");
  }

  ~KN7AA() override
  {
    try {
      flush_storage();
    } catch (const CException& error) {
      printf("%%NVRAM-F-NOSAVE: %s\n", error.displayText().c_str());
    }
  }

  void flush_storage() override
  {
    DS1287A::BatteryImage image;
    {
      std::lock_guard<std::recursive_mutex> lock(cSystem->get_device_bus_mutex());
      if (restoring) return;
      // Publish the whole image so a failed save leaves the old one intact.
      if (eeprom_dirty && !eeprom_path.empty()) {
        CSnapshotFile file(eeprom_path.c_str());
        if (fwrite(eeprom, 1, sizeof(eeprom), file.get()) != sizeof(eeprom))
          FAILURE(IO, "Cannot save Ruby EEPROM: " + eeprom_path);
        file.publish();
        eeprom_dirty = false;
      }
      if (!watch.take_battery_image(image)) return;
    }
    try {
      watch.save_battery(image);
    } catch (...) {
      std::lock_guard<std::recursive_mutex> lock(cSystem->get_device_bus_mutex());
      watch.mark_battery_dirty();
      throw;
    }
  }

  void finalize_restore() noexcept override
  {
    restoring = false;
    eeprom_dirty = true;
    watch.mark_battery_dirty();
  }

  int RestoreState(FILE* file) override
  {
    // Keep the last good images if this or a later device fails to restore.
    flush_storage();
    restoring = true;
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
    forced_ecc = 0;
    map_error = tag_errors = dram_syndrome = 0;
    dram_parity_line = ~U64(0);
    ecc_line = ~U64(0);
    parity_line = ~U64(0);
    map_line = ~U64(0);
    watch.set_reset(true);
    watch.set_reset(false);
    sample = std::chrono::steady_clock::now();
    memset(node, 0, sizeof(node));
    if (!slot) memset(memory, 0, sizeof(memory));
    memset(iop, 0, sizeof(iop));
    std::fill_n(primary_lines, 256, ~0u);
    memset(pmap, 0, sizeof(pmap));
    memset(bmap, 0, sizeof(bmap));
    memset(bcache, 0, sizeof(bcache));
    boot_lines.reset();
    node[0x80 / 64] = 0x80000000;
    node[0xd00 / 64] = 0x80;
    memory[0] = 0x4000;
    memory[0xc0 / 64] = 3;
    constexpr u32 mcr[] = { 0, 4, 1, 5, 9, 13 };
    memory[0x2000 / 64] = mcr[cSystem->get_memory_bits() - 26];
    iop[0] = 0x62000; // Slot 8 I/O port
    if (kdm) attach_xmi(kdm);
  }

  bool decodes_memory_access(int index, u64 address, int size, bool write) const noexcept override
  {
    return (size == 32 || size == 64) && !(address & 63) && (index != Flash || !write);
  }

  u64 ReadMem(int index, u64 address, int) override
  {
    if (index >= Eeprom && index <= Tags && local != this)
      return local->ReadMem(index, address, 32);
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
      // Reading register C clears PF.
      if (reg == 12 && issuer) {
        const auto irq = watch.periodic_irq();
        if (irq.hz)
          issuer->ev4_clock_interrupt(2, sample - std::chrono::nanoseconds(irq.age_ns), irq.hz);
      }
      const u8 value = watch.read(unsigned(reg));
      update_irqs();
      return value;
    }
    case Control:
      switch (address) {
      case 0: { // WHAMI includes the wired-OR signals from all modules.
        u8 requests = 0, status = 0xff;
        for (const auto* cpu : modules) {
          requests |= cpu->misc;
          status &= cpu->leds;
        }
        return 0x80 | ((requests & 4) << 2) | ((status & 2) ? 0 : 0x20) | slot;
      }
      case 0x40: return leds;
      case 0x80: return pmask;
      case 0xc0: service(cSystem->device_access_time()); return interrupt_summary();
      case 0x100: // Gbus$Halt (Table 5-7)
        return ((irq_levels & ctrl_p_irq) ? 0x40 : 0) | 0x38 | ((node[0x80 / 64] >> 28) & 2);
      case 0x180: return misc;
      }
      break;
    case Tags: return address == 0x100 ? tag_access(false) : 0;
    case Node:
      if (node[0xd00 / 64] & 0x60)
        csr_parity(address);
      if (address == 0x40)
        return node[reg] | (node[0xc40 / 64] ? 0x40000 : 0);
      if (address == 0xc00 && modules.size() > 1) {
        // LMODE<17:16> identifies the LEVI revision. The six-way part
        // supports interrupt destinations above LSB node 3.
        const u32 revision = modules.size() > 4 ? 3 : 1;
        return (node[reg] & ~0x30000u) | (revision << 16);
      }
      if (address == 0xc80) {
        // Only registered Alpha CPUs have load-locked reservations.
        if (int(slot) >= cSystem->get_cpu_num()) return 0;
        u64 locked;
        const bool valid = static_cast<Ruby*>(cSystem)->cpu_lock_state(slot, locked);
        return (valid ? 0x80000000 : 0) | ((locked >> 5) & 0x1ffffffe);
      }
      return node[reg];
    case Memory:
      if (address == 0x40 && (memory[0x2140 / 64] & 0xe30))
        return memory[reg] | 0x40000;
      return memory[reg];
    case Iop:
      // The IPC issues the forced CA/CNF on a subsequent LSB cycle,
      // after the register write completes (IOP specification, Table 6-20).
      if (iop[0x2100 / 64] & 0xc00000) {
        const u32 error = (iop[0x2100 / 64] & 0x800000) ? 0x2001 : 0x801;
        iop[0x2100 / 64] &= ~0xc00000;
        iop[0x40 / 64] |= error;
        memory[0x40 / 64] |= error;
        local->node[0x40 / 64] |= error;
        if (cSystem->get_cpu_num()) cSystem->get_cpu(local->slot)->irq_h(4, true, 0);
      }
      if (iop[0x2100 / 64] & 0x1000) {
        // IPCDR.FRC_DAT_PE corrupts returned data. The transmitter
        // records TDE and latches CDPE2 on subsequent mismatches.
        if (iop[0x40 / 64] & 0x80) {
          iop[0x40 / 64] |= 0x100;
        } else {
          iop[0x40 / 64] |= 0x281;
          local->node[0x40 / 64] |= 0x81;
          if (cSystem->get_cpu_num()) cSystem->get_cpu(local->slot)->irq_h(4, true, 0);
        }
      }
      if (address >= 0xa00 && address <= 0xac0) {
        auto& count = local->pending[reg - 0xa00 / 64];
        if (count) --count;
        local->update_irqs();
        if (local->isolated()) return 0;
        const u32 vector = iop[reg];
        iop[reg] = 0; // LILID reads consume the interrupt ID.
        return vector;
      }
      if (address == 0x40 && (iop[0x2000 / 64] & 0x1ffff0))
        return iop[reg] | 0x40000; // LBER.NSES reflects IPCNSE errors.
      return iop[reg];
    }
    return 0;
  }

  void WriteMem(int index, u64 address, int, u64 data) override
  {
    if (index >= Eeprom && index <= Tags && local != this)
      return local->WriteMem(index, address, 32, data);
    const size_t reg = address >> 6;
    const u32 value = u32(data);
    switch (index) {
    case Eeprom:
      if (eeprom[reg] != u8(value)) {
        eeprom[reg] = u8(value);
        eeprom_dirty = true;
      }
      break;
    case Watch:
      service(cSystem->device_access_time());
      watch.write(unsigned(reg), u8(value));
      update_irqs();
      break;
    case Control:
      switch (address) {
      case 0x40: leds = u8(value); break;
      case 0x80:
        pmask = u8(value);
        update_halt();
        break;
      case 0xc0:
        if (value & 0x40) ipi = false;
        update_irqs();
        break;
      case 0x100:
        if (value & 0x40) {
          irq_levels &= ~ctrl_p_irq;
          update_halt();
        }
        break;
      case 0x140:
        // Any write to Gbus$LSBRST resets the entire LSB (KN7AA, p. 7-16).
        if (cSystem->get_cpu_num()) cSystem->RequestSystemReset();
        else lsb_reset = true;
        break;
      case 0x180: misc = u8(value | 0xf8); break;
      }
      break;
    case Tags:
      if (address == 0x100) tag_access(true);
      if (address == 0) node[0xd00 / 64] |= 0x80;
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
          cSystem->get_cpu(slot)->irq_h(4, false, 0);
        break;
      case 0x80:
        node[reg] = (node[reg] & ~value & 0x90000000) | (value & 0x20000001);
        update_halt();
        break;
      case 0xc80:
        if ((value & 0x80000000) && int(slot) < cSystem->get_cpu_num())
          cSystem->cpu_clear_lock(slot);
        break;
      case 0xd00: {
        std::lock_guard<std::mutex> lock(cache_mutex);
        node[reg] = value & 0x7ff;
        if (value & 0x18) {
          // The address is split between the cache index and the physical
          // tag programmed through LTAGA and LTAGW (Tables 9-18, 9-19).
          ecc_line = (u64(node[0xd80 / 64] & 0xfff000) << 10) |
                     ((node[0xd40 / 64] & 0x1fffe) << 5);
        }
        break;
      }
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
      if (address == 0xc00)
        post_mailbox(data);
      else if (address == 0x40) {
        iop[reg] &= ~value;
        if (cSystem->get_cpu_num() && !iop[reg] && !local->node[0x40 / 64] && !local->node[0xc40 / 64])
          cSystem->get_cpu(local->slot)->irq_h(4, false, 0);
      } else if (address == 0x80)
        iop[reg] = value & 0x80000001;
      else if (address == 0x2000)
        iop[reg] = (value & 0x80000000) | (iop[reg] & ~value & 0x1fffff);
      else if (address == 0x2100)
        iop[reg] = value & 0xffc03c0f;
      else if (address >= 0x200 && address <= 0x3c0)
        iop[reg] = value & 0xfffe07ff;
      else if (address == 0xb00 || address == 0x2040 || address == 0x2080)
        iop[reg] = value;
      break;
    case Broadcast:
      // Four I/O levels and one interprocessor interrupt per LSB node.
      // An isolated node still receives its own diagnostic broadcasts.
      for (auto* cpu : modules) {
        if (cpu != local && (local->isolated() || cpu->isolated())) continue;
        if (!address) {
          const u32 levels = value >> (4 * cpu->slot);
          for (unsigned i = 0; i < 4; ++i)
            if ((levels & (1 << i)) && cpu->pending[i] < 4) ++cpu->pending[i];
        } else if (value & (1u << cpu->slot)) {
          cpu->ipi = true;
        }
        cpu->update_irqs();
      }
      break;
    }
  }
};

void Ruby::attach_board_devices(CConfigurator* cfg)
{
  auto* serial = new RubySerial(cfg, this);
  modules.push_back(new KN7AA(cfg, this, *serial));
  while (auto* cpu = cfg->find_direct_child(("cpu" + std::to_string(modules.size())).c_str())) {
    auto* local = new RubySerial(cpu, this, false);
    modules.push_back(new KN7AA(cpu, this, *local, modules.front()));
  }
}

u8 Ruby::read_module_leds(std::array<u8, module_slots>& values) const
{
  // Each CPU has a private Gbus. A bus read would follow the current requester.
  u8 populated = 0;
  for (const auto* module : modules) {
    const unsigned slot = module->node_id();
    values.at(slot) = module->led_register();
    populated |= u8(1u << slot);
  }
  return populated;
}

Ruby::HaltState Ruby::halt_state() const
{
  // KA7AA handles Ctrl/P in its own console loop.
  if (!get_cpu_num() || modules.empty()) return HaltState::Unsupported;
  return modules.front()->halt_state();
}

bool Ruby::request_halt()
{
  return halt_state() == HaltState::Ready && modules.front()->latch_ctrl_p();
}

Ruby::KN7AA* Ruby::requester(const CSystemComponent* source) const noexcept
{
  for (int i = 1; source && i < get_cpu_num(); ++i)
    if (get_cpu(i) == source) return modules[i];
  return modules.front();
}

void Ruby::select_bus_master(CSystemComponent* source)
{
  // The private Gbus follows the issuing processor, not the LSB target.
  if (get_cpu_num()) modules.front()->select(requester(source), source);
}

void Ruby::bind_board_devices()
{
  // The Gbus is mapped here, before CPU initialization loads an EV4 stream.
  auto* cpu = config()->find_direct_child("cpu0");
  const bool run_console = cpu && cpu->get_class_id() == c_ev6v;
  // Load battery state only on power-up, never on a Gbus reset.
  modules.front()->load_nvram(config(), run_console);
  for (size_t i = 1; i < modules.size(); ++i) modules[i]->seed_secondary(run_console);
  if (auto* slot = config()->find_direct_child("xmi0.4"))
    modules.front()->attach_xmi(static_cast<CKDM70*>(static_cast<CDiskController*>(slot->get_device())));
#if defined(IDB)
  if (run_console) run_board_cpu();
#endif
}

// The emulator worker owns both the interpreter and its serial polling.
void Ruby::run_board_cpu()
try
{
  const char* path = config()->get_text_value("rom.srom");
  std::ifstream rom(path, std::ios::binary);
  u8 pcache[8192];
  if (!rom) FAILURE(IO, std::string("Cannot open Ruby SROM ") + path);
  if (!rom.read(reinterpret_cast<char*>(pcache), sizeof(pcache)))
    FAILURE(IO, std::string("Cannot read Ruby SROM ") + path);

  // The CPU shifts the first serial bit into bit zero and starts fetching
  // at PC zero from the P-cache (EK-KA7AA-TM, sections 5.1.1 and 8.2.1).
  for (auto& byte : pcache)
    byte = bitswap<8>(byte, 0, 1, 2, 3, 4, 5, 6, 7);

  // Gbus$LSBRST restarts the serial load and self-tests, preserving
  // EEPROM, watch RAM and the console connection (EK-KA7AA-TM, 8.1).
  for (;;) {
    run_srom(pcache);
    flush_storage();
    std::lock_guard<std::recursive_mutex> lock(get_device_bus_mutex());
    for (auto* board : modules) board->reset_console();
  }
}
catch (const CException&) {
  throw;
}
catch (const std::exception& e) {
  FAILURE_1(System, "Ruby console failed: %s", e.what());
}

// State that survives an instruction boundary. Operand temporaries and
// fault recovery stay local to a single execution slice.
struct Ruby::Processor
{
  Ruby& system;
  KN7AA* module;
#if defined(IDB)
  static constexpr bool trace_boot = true;
#else
  static constexpr bool trace_boot = false;
#endif
  unsigned count = 1;
  u32 r[16]{}, ipr[256]{};
  // The SROM clears BIU_CTL.FHIT after initializing the tags. The console
  // image then lives in valid B-cache lines while main memory is offline.
  static constexpr u32 cache_bytes = 4u << 20;
  unsigned console_start = 0;
  std::vector<u32> broadcasts;
  enum : u32 {
    ksp = 0x00, isp = 0x04, cpuid = 0x0e, pcbb = 0x10, ipl = 0x12,
    sirr = 0x14, sisr = 0x15, iccs = 0x18, nicr = 0x19, icr = 0x1a, todr = 0x1b,
    mapen = 0x38, tbia = 0x39, tbis = 0x3a, pme = 0x3d, sid = 0x3e, tbchk = 0x3f,
    lmbox = 0x79, pcscr = 0x7c, ecr = 0x7d,
    chalt = 0xb0, vmar = 0xd0, vtag = 0xd1, vdata = 0xd2, icsr = 0xd3, pamode = 0xe7,
    bpcr = 0xd4, tbsts = 0xed, pcadr = 0xf2, pcsts = 0xf4,
    savpc = 0x2a, savpsl = 0x2b, pcctl = 0xf8, pctag = 0x01800000, pcdap = 0x01c00000
  };
  // The system page table is physical. P0/P1 page tables are themselves
  // mapped through system space (CPU manual, section 2.5).
  struct Translation { u32 page = ~0u, pte = 0, address = 0; };
  unsigned mode = 0, previous_mode = 0;
  Translation tb[96];
  bool recovery_console = false;
  // Retain the rest of a sequential instruction fetch across MTPR MAPEN.
  // CONTINUE places the following REI in the same aligned longword, while
  // its stack reads use the new mapping (VAX Architecture Standard, 4.2).
  u32 instruction_word = 0, next_byte = 0;
  static constexpr u32 no_write = ~0u;
  u32 queued_address = no_write, previous_word = 0;
  unsigned grom_reads = 0;
  u32 ecc_address = no_write, ecc_syndrome = 0;
  bool soft_error = false, hard_error = false;
  unsigned csr_error_delay = 0;
  // With the VIC disabled, VMAR selects the diagnostic row and longword
  // (CPU manual, Tables 2-18 to 2-20).
  u32 tags[64]{}, data[512]{};
  u32 fill_low = 0, read_high = 0;
  // PCTAG has a separate IPR for each 32-byte P-cache block (Table 2-44).
  u32 pc_tags[256]{};
  u8 pc_parity[1024]{};
  unsigned tag_writes = 0;
  u8 history[512];
  unsigned history_index = 0;
  bool interval_request = false;
  // Performance monitor (CPU functional specification, section 16.2).
  // The console times an interval using the Ebox cycle/instruction pair.
  u16 counters[2]{};
  unsigned cycle_phase = 0;
  bool interrupt_stack = true;
  std::optional<u32> halted_ksp;
  u32 psw = 0;
  bool zero = false, negative = false, overflow = false, carry = false;
  static constexpr unsigned instructions_per_us = 13;
  unsigned clock_phase = 0;
  // Internal cycles of PUSHR/POPR can sample HALT_H mid-instruction.
  // Keep that request until the next instruction boundary.
  bool halt_pending = false;
  // Keep the diagnostic guard for unattended boots. An attached
  // terminal can wait indefinitely at the firmware prompt.
  bool interactive = false;
  unsigned limit = 60000000;

  Processor(Ruby& owner, KN7AA* board)
    : system(owner), module(board)
  {
    module->cache.assign(cache_bytes / sizeof(u32), 0);
    ipr[0x13] = 4; // No pending AST before the first process context is loaded.
    ipr[pamode] = 1; // Ruby uses 32-bit physical addresses.
    ipr[savpsl] = 3u << 8; // Initial power-up (CPU manual, Table 9-2).
    ipr[sid] = 0x17000002; // Unpatched microcode revision 2 (Table 2-16).
    memset(history, 4, sizeof(history)); // Neutral history is 0100.
  }

  void execute(const u8 (&pcache)[8192], unsigned budget);
};

void Ruby::run_srom(const u8 (&pcache)[8192])
{
  std::vector<Processor> cpus;
  cpus.reserve(modules.size());
  for (auto* board : modules) cpus.emplace_back(*this, board);
  // Switch only between instructions, including interlocked queue and
  // bit operations. Every processor starts from the same serial image.
  for (;;) {
    for (auto& cpu : cpus) {
      CheckForShutdown();
      modules.front()->select(cpu.module);
      cpu.execute(pcache, 4096);
      if (cpu.module->lsb_reset) {
        modules.front()->select(modules.front());
        return;
      }
    }
  }
}

void Ruby::Processor::execute(const u8 (&pcache)[8192], unsigned budget)
{
  auto& pc = r[15];
  auto& cache = module->cache;

  // INSQUE and REMQUE can modify links in several shared lines.
  auto publish_stores = [&]() {
    for (u32 base : broadcasts) module->finish_broadcast(base);
    broadcasts.clear();
  };
  auto probe_tag = [&](u32 address) {
    // Freeze on tag, tag-control or primary fill errors until BIU_STAT clears.
    if (!(ipr[0xa4] & 0x50c)) ipr[0xa2] = module->probe_tag(address);
  };
  auto cache_word = [&](u32 address, unsigned bytes, bool write) -> u32* {
    if (!(ipr[0xa0] & 1) || address >= (console_start ? 0xf0000000u : cache_bytes) ||
        (address & (bytes - 1)))
      FAILURE_1(NotImplemented, "SROM B-cache access at %08X", address);
    if (!(ipr[0xa0] & 8)) {
      probe_tag(address);
      if (!module->bcache_hit(address, write, console_start ? &broadcasts : nullptr)) {
        auto* line = cache.data() + ((address & 0x3fffc0) >> 2);
        if (!console_start || !module->console_refill(address, line) ||
            !module->bcache_hit(address, write, &broadcasts))
          FAILURE_1(NotImplemented, "SROM B-cache miss at %08X", address);
      }
    }
    return &cache[(address & (cache_bytes - 1)) >> 2];
  };

  const CKDM70::Dma dma{[&](u32 address, u32& word, bool write) {
    if ((address & 3) || !module->console_ram(address)) return false;
    auto* target = cache_word(address, 4, write);
    if (write) *target = word;
    else word = *target;
    return true;
  }};

  struct MemoryFault { u32 vector, va, flags, pte; };
  auto invalidate = [&](bool all) {
    for (auto& entry : tb)
      if (all || entry.page < 0x400000) entry = {};
  };
  auto lookup = [&](u32 va) -> Translation& { return tb[(va >> 9) % 96]; };
  auto physical = [&](u32 pa) {
    if (ipr[pamode]) return pa;
    return pa & 0x20000000 ? pa | 0xc0000000 : pa & 0x3fffffff;
  };
  auto translate = [&](u32 va, bool write, unsigned access = 4, bool probe = false) -> u32 {
    if (!ipr[mapen]) return physical(va);
    const u32 flags = write ? 4 : 0;
    auto& entry = lookup(va);
    if (entry.page != (va >> 9)) {
      const bool process = !(va & 0x80000000);
      u32 address = va;
      if (process) {
        const bool p1 = va & 0x40000000;
        const unsigned base = p1 ? 10 : 8;
        const u32 vpn = (va & 0x3fffffff) >> 9;
        if ((vpn >= (ipr[base + 1] & 0x3fffff)) != p1)
          throw MemoryFault{0x20, va, flags | 1, 0};
        address = ipr[base] + vpn * 4;
      }
      const u32 vpn = (address & 0x7fffffff) >> 9;
      if (!(address & 0x80000000) || vpn >= ipr[0x0d])
        throw MemoryFault{0x20, va, flags | (process ? 3u : 1u), 0};
      u32 slot = physical(ipr[0x0c] + vpn * 4);
      u32 pte = *cache_word(slot, 4, false);
      if (process) {
        if (!(pte & 0x78000000)) throw MemoryFault{0x20, va, flags | 2, slot};
        if (!(pte & 0x80000000))
          throw MemoryFault{0x24, va, flags | 2, slot};
        slot = physical((pte << 9) | (address & 511));
        pte = *cache_word(slot, 4, false);
      }
      entry = {va >> 9, pte, slot};
    }
    // Check protection and validity before the modify assist.
    static constexpr u8 readers[] = {0,0,1,1,15,3,3,3,7,7,7,7,15,15,15,15};
    static constexpr u8 writers[] = {0,0,1,0,15,3,1,0,7,3,1,0,7,3,1,0};
    const unsigned prot = (entry.pte >> 27) & 15;
    if (access == 4) access = mode;
    if (!((write ? writers : readers)[prot] & (1u << access)))
      throw MemoryFault{0x20, va, flags, entry.address};
    // PROBE tests protection, independent of residency or modification.
    if (probe) {
      if (!(entry.pte & 0x80000000)) entry = {};
      return 0;
    }
    if (!(entry.pte & 0x80000000))
      throw MemoryFault{0x24, va, flags, entry.address};
    if (write && !(entry.pte & 0x04000000))
      throw MemoryFault{0x3c, va, flags, entry.address};
    return physical((entry.pte << 9) | (va & 511));
  };
  auto virtual_word = [&](u32 va, unsigned bytes, bool write) {
    return cache_word(translate(va, write), bytes, write);
  };

  auto read_byte = [&](u32 address) -> u8 {
    return u8(*virtual_word(address, 1, false) >> (8 * (address & 3)));
  };
  auto write_byte = [&](u32 address, u8 byte) {
    auto& word = *virtual_word(address, 1, true);
    const unsigned shift = 8 * (address & 3);
    word = (word & ~(0xffu << shift)) | (u32(byte) << shift);
  };
  auto fetch = [&]() -> u8 {
    if (console_start) {
      if (!(pc & 3) || pc != next_byte)
        instruction_word = *virtual_word(pc, 1, false);
      const u8 byte = u8(instruction_word >> ((pc & 3) * 8));
      next_byte = ++pc;
      return byte;
    }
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

  enum : u32 {
    watch_ram = 0xf6000500, whami = 0xf7000000, led_port = 0xf7000040,
    pmask = 0xf7000080, misc_port = 0xf7000180,
    ltagrw = 0xf7800100, node_base = 0xf8000000
  };
  auto gbus = [](u32 address) { return U64(0x300000000) | address; };
  auto grom_byte = [](u32 address) {
    return address >= 0xf0000000 && address < 0xf3800000 && !(address & 63);
  };
  auto deferred = [&](u32 address) -> u32 {
    if (!(address & 3)) return *virtual_word(address, 4, false);
    // A VAX indirect address can straddle two longwords or cache lines.
    u32 value = 0;
    for (unsigned i = 0; i < 4; ++i)
      value |= u32(read_byte(address + i)) << (8 * i);
    return value;
  };
  auto effective = [&](unsigned spec, unsigned bytes, bool write) -> u32 {
    u32 offset = 0;
    if (spec >= 0x40 && spec < 0x4f) {
      offset = r[spec & 15] * bytes;
      spec = fetch();
    }
    auto& base = r[spec & 15];
    if (!write && spec == 0x8f) { // Inline data used as a string address
      const u32 address = pc;
      pc += bytes;
      return address + offset;
    }
    if (spec >= 0x60 && spec < 0x6f) return base + offset;
    if (spec >= 0x70 && spec < 0x7f) {
      base -= bytes;
      return base + offset;
    }
    if (spec >= 0x80 && spec < 0x8f) {
      const u32 address = base + offset;
      base += bytes;
      return address;
    }
    if (spec == 0x9f) return immediate(4) + offset;
    if (spec >= 0x90 && spec < 0x9f) {
      const u32 address = deferred(base);
      base += 4;
      return address + offset;
    }
    // PC-relative displacements use the PC after the displacement bytes.
    u32 displacement;
    switch (spec >> 4) {
    case 0xa: case 0xb: displacement = s8(fetch()); break;
    case 0xc: case 0xd: displacement = s16(immediate(2)); break;
    case 0xe: case 0xf: displacement = immediate(4); break;
    default: FAILURE_3(NotImplemented, "SROM %s %02X at %08X",
                       write ? "destination" : "source", spec, pc - 1);
    }
    const u32 address = base + displacement;
    return offset + ((spec & 0x10) ? deferred(address) : address);
  };
  // Decode once for read-modify-write operands, including CPU CSRs.
  struct Operand { u32* word; u32 port; u32 original = 0; bool ram = false; };
  const u32 node_end = node_base + u32(system.modules.size()) * 0x400000;
  auto cpu_csr = [&](u32 address) {
    return address >= node_base && address < node_end && (address & 0x3fffff) < 0x1000;
  };
  auto absent_csr = [&](u32 address) {
    return address >= node_base && address < 0xf9c00000 && !cpu_csr(address);
  };
  auto lcnr = [&](u32 address) { return cpu_csr(address) && (address & 0x3ffffc) == 0x80; };
  auto longword_csr = [&](u32 address) {
    return lcnr(address) ||
           (address >= 0xfa000000 && address < 0xfa002104);
  };
  // One pending longword is enough for the console's write-queue test.
  // Forward the new data to matching physical addresses. In force-hit mode
  // a different physical tag can still read the previous B-cache data
  // until an IPR, I/O or conflicting access drains the queue (section 3.3).
  unsigned op = 0;
  bool map_fault = false;
  u32 read_address = no_write;
  auto memory_operand = [&](u32 address, unsigned bytes, bool write) -> Operand {
    // ADAWI must fault before a misaligned destination can touch a device.
    if (op == 0x58 && write && (address & 1)) return {nullptr, address};
    const u32 va = address;
    address = translate(va, write);
    if (!write && address < 0xf0000000) {
      read_address = address;
      if (console_start && !(ipr[0xa0] & 8) && module->console_map_fault(address)) {
        // Abort the miss before reading data. MOVL takes the machine
        // check after decoding the source and before writing its target.
        if (op != 0xd0) FAILURE(NotImplemented, "Console P-map fault outside MOVL");
        map_fault = true;
        return {nullptr, no_write};
      }
    }
    if (console_start && (ipr[0xa0] & 9) == 9 && address < 0xf0000000 &&
        bytes == 4 && !(address & 3)) {
      const u32 index = address & (cache_bytes - 1);
      auto* word = cache_word(index, 4, write);
      if (write) {
        queued_address = address;
        previous_word = *word;
      } else if ((address >> 5) == (queued_address >> 5)) {
        queued_address = no_write;
      } else if (index == (queued_address & (cache_bytes - 1))) {
        return {&previous_word, 0};
      }
      return {word, 0};
    }
    queued_address = no_write;
    // After memory configuration, byte and unaligned operands can use
    // any physical RAM page. B-cache size only limits the tag index.
    if (address < (console_start ? 0xf0000000u : cache_bytes)) {
      if (bytes == 4 && (!console_start || !(address & 3)))
        return {cache_word(address, 4, write), 0};
      return {nullptr, va, 0, true};
    }
    // Each of the three DUARTs has four registers spaced 64 bytes apart.
    if (address >= 0xf4000000 && address <= 0xf50000c0 && !(address & 0x7fff3f))
      return {nullptr, address};
    if (address >= 0xf3800000 && address < 0xf3880000 && !(address & 63)) // EEPROM
      return {nullptr, address};
    if (address >= 0xf6000000 && address < 0xf6001000 && !(address & 63))
      return {nullptr, address};
    if (!write && grom_byte(address)) {
      if (!module->has_grom())
        FAILURE_1(Configuration, "Ruby SROM read at %08X requires rom.grom", address);
      return {nullptr, address};
    }
    if (write && (address == 0xfe000000 || address == 0xfe000040))
      return {nullptr, address};
    // Slot 7 holds the MS7AA and slot 8 holds the IOP. The console
    // also probes the gaps in the IOP CSR map (IOP spec, section 2.2).
    if (address >= 0xf9c00000 && address <= 0xf9c04200 && !(address & 63))
      return {nullptr, address};
    if (longword_csr(address) && (address & 63) + bytes <= 4) {
      // LCNR and IOP registers use longword transfers. Preserve other
      // lanes without a second read of a live register.
      if (bytes < 4)
        return {nullptr, address, u32(system.ReadMem(gbus(address & ~3u), 32, nullptr))};
      return {nullptr, address};
    }
    // LDEV identifies each of the nine LSB slots.
    if (!write && address >= node_base && address <= 0xfa000000 && !(address & 0x3fffff))
      return {nullptr, address};
    if (cpu_csr(address) &&
        (!(address & 63) || (!write && (address & 63) + bytes <= 4)))
      return {nullptr, address};
    // No CSR responds beyond the local node register block.
    if (address >= node_base && address < node_end)
      return {nullptr, address};
    switch (address) {
    case 0xf70000c0: return {nullptr, address}; // Gbus interrupt summary
    case 0xf7000140: // Gbus system reset
      if (!write) break;
      return {nullptr, address};
    case 0xf7000100: return {nullptr, address}; // Gbus$Halt
    case whami:
      if (write) break;
      return {nullptr, address};
    case led_port: case pmask: case misc_port: case ltagrw:
      return {nullptr, address};
    }
    FAILURE_2(NotImplemented, "SROM %s %08X", write ? "store to" : "load from", address);
  };
  auto location = [&](unsigned spec, bool write, unsigned bytes = 4) -> Operand {
    if (spec >= 0x50 && spec < 0x5f) return {&r[spec & 15], 0};
    return memory_operand(effective(spec, bytes, write), bytes, write);
  };
  auto load = [&](Operand src, unsigned bytes = 4) -> u32 {
    if (src.word) return *src.word;
    if (map_fault) return 0;
    if (src.ram) {
      u32 value = 0;
      for (unsigned i = 0; i < bytes; ++i)
        value |= u32(read_byte(src.port + i)) << (i * 8);
      return value;
    }
    read_address = src.port;
    if (absent_csr(src.port)) return 0;
    if (bytes < 4 && longword_csr(src.port))
      return src.original >> (8 * (src.port & 3));
    if (grom_byte(src.port)) ++grom_reads;
    return u32(system.ReadMem(gbus(src.port & ~3u), 32, nullptr)) >> ((src.port & 3) * 8);
  };
  auto source = [&](unsigned bytes = 4) -> u32 {
    const unsigned spec = fetch();
    if (spec < 0x40) return spec;
    if (spec == 0x8f) return immediate(bytes);
    return load(location(spec, false, bytes), bytes);
  };
  // The console injects check-bit errors into one quadword at a time using
  // DIAG_CTL.SW_ECC and BEDECC (Tables 2-52, 2-56 and 2-59).
  auto tag_error = [&](u32 address, bool write) {
    if (address >= cache_bytes || (ipr[0xa0] & 8)) return false;
    const unsigned error = module->console_tag_error(address);
    if (!error) return false;
    if (write) probe_tag(address); // Aborted stores never reach cache_word.
    // BIU_STAT freezes the first command and address. A second fault
    // sets BIU_SEO. Only reads take a synchronous machine check.
    if (ipr[0xa4] & 15) ipr[0xa4] |= 0x80;
    else {
      ipr[0xa4] |= (write ? 0x30 : 0x40) | (error << 2);
      ipr[0xa6] = address & ~31u;
    }
    if (write) hard_error = true;
    else soft_error = true;
    return true;
  };
  auto fill_error = [&](u32 address, u32 syndrome) {
    // DIAG_CTL.DIS_ECC_ERR suppresses CPU fill reporting while the
    // console tests the LSB receivers (EK-KA7AA-TM, Table 2-52).
    if (ipr[0xa1] & 0x8000) return false;
    // Each half of a quadword has independent check bits. Both errors
    // request a soft interrupt. A double-bit error also aborts the load.
    auto multiple = [](u32 bits) { return (bits & (bits - 1)) != 0; };
    const bool fatal = multiple(syndrome & 0x7f) || multiple(syndrome >> 7);
    ipr[0xa4] |= fatal ? 0x4100 : 0x300;
    ipr[0xa8] = syndrome;
    ipr[0xaa] = address & ~31u;
    soft_error = true;
    return fatal;
  };
  u32 discarded[2]{}, unaligned[2]{};
  u32 unaligned_address = 0;
  auto store_quad = [&](u32* dst, u64 bits) {
    if (dst == unaligned) {
      for (unsigned i = 0; i < 8; ++i)
        write_byte(unaligned_address + i, u8(bits >> (8 * i)));
    } else {
      dst[0] = u32(bits);
      dst[1] = u32(bits >> 32);
    }
  };
  auto quad = [&](unsigned spec, bool write, bool clear = false) -> u32* {
    if (spec >= 0x50 && spec < 0x5e) return &r[spec & 15];
    if ((spec >= 0x40 && spec < 0x4f) || (spec >= 0x60 && spec != 0x8f && spec != 0xff)) {
      const u32 va = effective(spec, 8, write);
      const u32 address = translate(va, write);
      if (!console_start) return cache_word(address, 8, write);
      if (write && tag_error(address, true)) return discarded;
      // Avoid unaligned host loads and stores. Two-operand arithmetic
      // also needs the old value of the destination.
      if ((address & 3) || (address & 511) > 504) {
        unaligned_address = va;
        unaligned[0] = unaligned[1] = 0;
        for (unsigned i = 0; i < 8; ++i)
          unaligned[i / 4] |= u32(read_byte(va + i)) << (8 * (i & 3));
        return unaligned;
      }
      auto* first = cache_word(address, 4, write);
      cache_word(address + 4, 4, write);
      if (write && address == ecc_address) ecc_address = no_write;
      if (clear && (ipr[0xa1] & 0x08000000)) {
        // A zero longword has check bits 0x0c in both halves.
        ecc_syndrome = (ipr[0xae] & 0x3fff) ^ (0x0c | (0x0c << 7));
        if (std::bitset<16>(ecc_syndrome).count() > 2)
          FAILURE(NotImplemented, "Console ECC syndrome");
        ecc_address = ecc_syndrome ? address : no_write;
      }
      if (!write && address == ecc_address && !(ipr[0xa4] & 0x100) &&
          fill_error(address, ecc_syndrome))
        return nullptr;
      return first;
    }
    FAILURE_2(NotImplemented, "SROM quadword operand %02X at %08X", spec, pc - 1);
  };
  // F, D and G share a normalized fraction. Keep the hidden bit at
  // bit 62 and round once to the destination precision (24, 56 or 53).
  struct Floating {
    u64 fraction;
    int exponent;
    bool sign;
  };
  constexpr u64 half = U64(1) << 62;
  auto unpack = [&](u64 bits, bool g) -> Floating {
    const unsigned shift = g ? 52 : 55;
    const int exp = int((bits & ~(U64(1) << 63)) >> shift);
    if (!exp) {
      if (bits >> 63) FAILURE(NotImplemented, "Console reserved floating operand");
      return {};
    }
    return {half | ((bits << (62 - shift)) & (half - 1)),
            exp - (g ? 1024 : 128), (bits >> 63) != 0};
  };
  auto pack = [&](Floating f, unsigned precision, u64& bits) -> unsigned {
    bits = 0;
    if (!f.fraction) return 0;
    const bool g = precision == 53;
    const unsigned shift = g ? 52 : 55;
    const unsigned drop = 63 - precision;
    f.fraction += U64(1) << (drop - 1);
    if (f.fraction >= half * 2) {
      f.fraction >>= 1;
      ++f.exponent;
    }
    const int exp = f.exponent + (g ? 1024 : 128);
    if (exp >= (g ? 2048 : 256)) return 8;
    if (exp <= 0) return 10;
    bits = (u64(f.sign) << 63) | (u64(exp) << shift) |
           (((f.fraction - half) >> drop) << (precision == 24 ? 32 : 0));
    return 0;
  };
  auto divide = [&](Floating dividend, Floating divisor) -> Floating {
    if (!dividend.fraction) return {};
    u64 rem = dividend.fraction;
    int power = dividend.exponent - divisor.exponent;
    if (rem < divisor.fraction) rem <<= 1;
    else ++power;
    u64 quotient = 0;
    for (unsigned i = 0; i < 57; ++i) {
      quotient = (quotient << 1) | u64(rem >= divisor.fraction);
      if (rem >= divisor.fraction) rem -= divisor.fraction;
      rem <<= 1;
    }
    return {quotient << 6, power, dividend.sign != divisor.sign};
  };
  auto multiply = [&](Floating a, Floating b) -> Floating {
    if (!a.fraction || !b.fraction) return {};
    u64 product;
    uemul64(a.fraction << 1, b.fraction << 1, &product);
    int power = a.exponent + b.exponent;
    if (product >= 2 * half) product >>= 1;
    else --power;
    return {product, power, a.sign != b.sign};
  };
  auto add_float = [&](Floating a, Floating b) -> Floating {
    if (!a.fraction) return b;
    if (!b.fraction) return a;
    if (a.exponent < b.exponent ||
        (a.exponent == b.exponent && a.fraction < b.fraction))
      std::swap(a, b);
    const unsigned diff = a.exponent - b.exponent;
    const u64 aligned = diff < 64 ? b.fraction >> diff : 0;
    if (a.sign == b.sign) {
      a.fraction += aligned;
      if (a.fraction >= 2 * half) {
        a.fraction >>= 1;
        ++a.exponent;
      }
    } else {
      a.fraction -= aligned;
      if (!a.fraction) return {};
      while (a.fraction < half) {
        a.fraction <<= 1;
        --a.exponent;
      }
    }
    return a;
  };
  auto float_bits = [&](bool short_real, bool g_format = false) -> u64 {
    const unsigned spec = fetch();
    if (spec < 0x40) return u64(0x4000 | (spec << (g_format ? 1 : 4))) << 48;
    u64 raw;
    if (spec == 0x8f) {
      raw = immediate(4);
      if (!short_real) raw |= u64(immediate(4)) << 32;
    } else if (short_real) {
      raw = load(location(spec, false));
    } else {
      const auto* src = quad(spec, false);
      if (!src) FAILURE(NotImplemented, "Console floating source ECC fault");
      raw = src[0] | (u64(src[1]) << 32);
    }
    return SWAP_VAXG(raw);
  };
  auto shift = [](u64 bits, int count) -> u64 {
    if (count >= 64) return 0;
    if (count >= 0) return bits << count;
    return u64(s64(bits) >> (count <= -64 ? 63 : -count));
  };

  auto processor_register = [&](bool write) -> u32 {
    queued_address = no_write;
    const u32 index = source();
    if (index >= pcdap && index < pcdap + sizeof(pcache) && !(index & 7))
      return index;
    if (index >= pctag && index < pctag + sizeof(pcache) && !(index & 31))
      return index;
    switch (index) {
    // Machine-check logout reads these implementation-dependent slots.
    // Return zero for unpopulated registers.
    case 0x44: case 0x90: case 0x91: case 0x92:
    case 0xe8: case 0xe9: // MMEADR, MMEPTE
    case 0xa2: // BC_TAG
    case 0xa6: // BIU_ADDR
    case 0xa8: case 0xaa: // FILL_SYND, FILL_ADDR
    case savpc: case savpsl: case sid: case pcadr:
      if (!write) return index;
      break;
    case sirr: case lmbox:
    case 0x7a: // INT.SYS
    case 0xae: // BEDECC
    case 0xb2: // SIO
    case tbia: case tbis: case tbchk:
      if (write) return index;
      break;
    case 0x01: case 0x02: case 0x03: // ESP, SSP, USP in the saved process context
    case 0xea: case 0xec: // MMESTS, TBADR
    case 0x26: // MCESR
    case mapen: case sisr: case iccs: case nicr: case icr: case todr:
    case 0x08: case 0x09: case 0x0a: case 0x0b: // P0BR, P0LR, P1BR, P1LR
    case 0x0c: case 0x0d: // SBR, SLR
    case 0x11: case 0x13: // SCBB, ASTLVL
    case ksp: case isp: case pcbb: case chalt: case pme: case cpuid: case ipl:
    case pcscr: case pamode: case ecr: case 0xa0: case 0xa1: case 0xa4:
    case vmar: case vtag: case vdata: case icsr: case bpcr: case tbsts: case pcsts: case pcctl:
      return index;
    }
    FAILURE_1(NotImplemented, "SROM processor register %08X", index);
  };
  // The interval counter reloads on carry. A second overflow before
  // acknowledgement sets ERR (EK-KA7AA-TM, Tables 2-47 through 2-49).
  auto tick_interval = [&]() {
    if (++ipr[icr]) return;
    ipr[icr] = ipr[nicr];
    if (ipr[iccs] & 0x80) ipr[iccs] |= 0x80000000;
    else interval_request = (ipr[iccs] & 0x40) != 0;
    ipr[iccs] |= 0x80;
  };
  auto drain_counters = [&]() {
    const u32 descriptor = *cache_word(ipr[0x11] + 0x58, 4, false);
    if ((descriptor & 7) != 3)
      FAILURE_1(NotImplemented, "Console performance descriptor %08X", descriptor);
    const u32 base = (descriptor & ~7u) + ipr[cpuid] * 16;
    for (unsigned i = 0; i < 2; ++i) {
      auto* dst = cache_word(base + 8 * i, 8, true);
      const u32 old = dst[0];
      dst[0] += counters[i];
      if (dst[0] < old) ++dst[1];
      counters[i] = 0;
    }
  };
  auto stack_index = [&]() -> u32 { return interrupt_stack ? isp : mode; };
  auto switch_stack = [&](unsigned target, bool use_isp) {
    ipr[stack_index()] = r[14];
    mode = target;
    interrupt_stack = use_isp;
    r[14] = ipr[stack_index()];
  };
  auto write_ipr = [&](u32 index, u32 value) {
    if (index >= pcdap) {
      pc_parity[(index - pcdap) >> 3] = u8(value);
      return;
    }
    if (index >= pctag) {
      pc_tags[(index - pctag) >> 5] = value & 0xfffff03f;
      ++tag_writes;
      return;
    }
    if (index >= 8 && index <= 0x0d) invalidate(index >= 0x0c);
    const unsigned word = (ipr[vmar] & 0x7fc) >> 2;
    switch (index) {
    // Console firmware loads the eight-bit CPU ID at power-up (Table 2-15).
    case cpuid: ipr[cpuid] = u8(value); break;
    case ksp: case 1: case 2: case 3: case isp:
      ipr[index] = value;
      if (index == stack_index()) r[14] = value;
      break;
    // This interpreter executes macroinstructions. Retain the revision
    // fields, but the write-only control-store strobes have no microcode here.
    case pcscr: ipr[pcscr] = value & 0x1f800000; break;
    case pamode: ipr[pamode] = value & 1; invalidate(true); break;
    case ecr:
      if (value & 0x80000000) counters[0] = counters[1] = 0;
      ipr[ecr] = value & 0x7fffffff;
      break;
    case pme:
      if ((ipr[ecr] & 0x10000) && !(value & 1)) drain_counters();
      ipr[ecr] = (ipr[ecr] & ~0x10000u) | ((value & 1) << 16);
      break;
    case iccs:
      // Enabling IE with a latched INTR posts a request. Interrupt entry
      // acknowledges the request, but only software can clear INTR.
      if (!(value & 0x40) || (value & 0x80)) interval_request = false;
      else if ((ipr[iccs] & 0xc0) == 0x80) interval_request = true;
      ipr[iccs] = (ipr[iccs] & ~value & 0x80000080) | (value & 0x41);
      if (value & 0x10) ipr[icr] = ipr[nicr]; // XFR
      else if ((value & 0x21) == 0x20) tick_interval(); // SGL while stopped
      break;
    case 0x7a: // INT.SYS request resets (CPU functional spec, Table 10-3)
      if (value & 0x08000000) soft_error = false;
      if (value & 0x01000000) interval_request = false;
      break;
    case sirr:
      if (value & 15) ipr[sisr] |= 1u << (value & 15);
      break;
    case sisr: ipr[sisr] = value & 0xfffe; break;
    case ipl: ipr[ipl] = value & 0x1f; break;
    case 0xb2: // SIO drains pending I/O writes.
      if (csr_error_delay) {
        csr_error_delay = 0;
        hard_error = true;
      }
      break;
    // The SPT starts on a 512-byte boundary (CPU manual, figure 2-3).
    case 0x0c: ipr[index] = value & (ipr[pamode] ? 0xfffffe00u : 0x3ffffe00u); break;
    // P0LR/P1LR share their PCB slots with ASTLVL/PME. MFPR must
    // return just the page count, as it does after LDPCTX.
    case 0x09: case 0x0b: case 0x0d: ipr[index] = value & 0x3fffff; break;
    case mapen: ipr[mapen] = value & 1; invalidate(true); break;
    case tbia: invalidate(true); break;
    case tbis:
      if (lookup(value).page == (value >> 9)) lookup(value) = {};
      break;
    case bpcr: // Diagnostic access to the branch history table (Tables 2-22, 2-23).
      ipr[bpcr] = value & 0xffff0000;
      if (value & 0x40) memset(history, 4, sizeof(history));
      if (value & 0x100) history[history_index++ & 511] = value & 15;
      if (value & 0x80) history_index = 0;
      break;
    case icsr:
      if (value & 4) ipr[icsr] = 0; // Writing LOCK clears the error.
      ipr[icsr] = (ipr[icsr] & ~1u) | (value & 1);
      break;
    case vmar:
      if (!(ipr[icsr] & 4)) ipr[vmar] = value & 0x7fc;
      break;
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
    case pcsts:
      if (value & 1) ipr[pcsts] &= ~0x1ffu;
      ipr[pcsts] &= ~(value & 0x600);
      break;
    case 0xa4: case tbsts: // Clear latched errors on write.
      ipr[index] &= ~value;
      break;
    default: ipr[index] = value;
    }
  };
  auto read_ipr = [&](u32 index) -> u32 {
    // V4.3 copies its temporary SP to KSP before saving the interrupted
    // stacks. Supply the original KSP for that read on the interrupt stack.
    if (index == ksp && halted_ksp && interrupt_stack && !ipr[mapen] &&
        ipr[ksp] == r[14]) {
      const u32 saved = *halted_ksp;
      halted_ksp.reset();
      return saved;
    }
    if (index >= pcdap) return pc_parity[(index - pcdap) >> 3];
    if (index >= pctag) return pc_tags[(index - pctag) >> 5];
    const unsigned word = (ipr[vmar] & 0x7fc) >> 2;
    switch (index) {
    case ksp: case 1: case 2: case 3: case isp:
      return index == stack_index() ? r[14] : ipr[index];
    // BIU_CTL reads return the complement of both interleaved CSRs.
    // DIAG_CTL itself is write-only (CPU manual, Tables 2-51 and 2-52).
    case 0xa0: {
      constexpr u32 diag = 0x0fe088c0;
      return ~((ipr[0xa0] & ~diag) | (ipr[0xa1] & diag));
    }
    case pme: return (ipr[ecr] >> 16) & 1;
    case bpcr: return ipr[bpcr] | history[history_index++ & 511];
    case pcsts: return ipr[pcsts] | 0xfffff800;
    case vmar: return ipr[vmar] & ~4u; // longword select is write-only
    case vtag: return tags[word >> 3] | 0x600;
    case vdata:
      if (word & 1) return read_high;
      read_high = data[word + 1];
      return data[word];
    default: return ipr[index];
    }
  };

  auto& ap = r[12];
  auto& fp = r[13];
  auto& sp = r[14];
  // Queue instructions must be restartable even when the second link
  // takes a page fault. Check every destination before changing any link.
  auto check_long_write = [&](u32 address) {
    translate(address, true);
    if ((address & 511) > 508) translate(address + 3, true);
  };
  auto write_long = [&](u32 address, u32 data) {
    if (address & 3) {
      if ((address & 511) > 508) translate(address + 3, true);
      for (unsigned i = 0; i < 4; ++i) write_byte(address + i, u8(data >> (8 * i)));
    } else *virtual_word(address, 4, true) = data;
  };
  auto push = [&](u32 data) {
    sp -= 4;
    write_long(sp, data);
  };
  auto pop = [&]() {
    const u32 data = deferred(sp);
    sp += 4;
    return data;
  };
  auto branch = [&](bool take, bool word = false) {
    const s32 displacement = word ? s16(immediate(2)) : s8(fetch());
    if (take) pc += displacement;
  };
  auto set_nz = [&](s64 result) {
    zero = result == 0;
    negative = result < 0;
    overflow = false;
  };
  auto status = [&]() -> u32 {
    return (u32(interrupt_stack) << 26) | (mode << 24) | (previous_mode << 22) |
           (ipr[ipl] << 16) | psw |
           (negative << 3) | (zero << 2) | (overflow << 1) | u32(carry);
  };
  auto set_psw = [&](u32 flags) {
    psw = flags & 0xe0;
    negative = flags & 8;
    zero = flags & 4;
    overflow = flags & 2;
    carry = flags & 1;
  };
  // Console entry (CPU manual, section 9.3 and Table 9-2).
  auto enter_console = [&](u32 start, u32 reason, unsigned count) {
    if (!console_start || !ipr[chalt])
      FAILURE_1(NotImplemented, "SROM HALT at %08X", start);
    // The guest may power down at the console without leaving this loop.
    // Synchronize the disks as well as the board's battery-backed state.
    system.flush_storage();
    // Save the resume PC and the active stack without an SCB frame.
    ipr[savpc] = pc;
    ipr[savpsl] = (status() & 0xffff00ff) | (reason << 8) | (ipr[mapen] << 15);
    ipr[mapen] = 0;
    invalidate(true);
    switch_stack(0, true);
    if (reason == 2 && (ipr[savpsl] & 0x8000)) halted_ksp = ipr[ksp];
    previous_mode = 0;
    ipr[ipl] = 31;
    set_psw(0);
    queued_address = no_write;
    pc = ipr[chalt];
    if (trace_boot) {
      printf("%%SYS-I-CONSOLE: HALT PC=%08X CHALT=%08X SAVPC=%08X SAVPSL=%08X "
             "ISP=%08X PSL=%08X instructions=%u\n",
             start, pc, ipr[savpc], ipr[savpsl], sp, status(), count);
    }
  };
  auto enter_vector = [&](u32 offset, u32 level) {
    const u32 vector = *cache_word(ipr[0x11] + offset, 4, false);
    if (vector & 2) FAILURE_1(NotImplemented, "Console SCB vector %08X", vector);
    const u32 psl = status();
    const bool change_mode = offset >= 0x40 && offset <= 0x4c;
    const unsigned target = change_mode ? (offset - 0x40) >> 2 : 0;
    previous_mode = offset >= 0x50 && offset != 0xc8 ? 0 : mode;
    switch_stack(target < mode ? target : mode, interrupt_stack || (vector & 1));
    push(psl);
    push(pc);
    // Exceptions serviced on the interrupt stack run at IPL 31.
    ipr[ipl] = (offset == 4 && (vector & 1)) ? 0x1f : level;
    psw = 0;
    negative = zero = overflow = carry = false;
    pc = vector & ~3u;
  };
  auto check_integer_overflow = [&]() {
    if (overflow && (psw & 0x20)) {
      enter_vector(0x34, ipr[ipl]); // Trap after storing the result and flags.
      push(1);
    }
  };
  auto machine_check = [&](u32 start, unsigned op, u32 address) {
    pc = start;
    enter_vector(4, ipr[ipl]);
    push(op << 16); // VR clear, source autoincrement can have taken place
    push(0);        // Q
    push(address);
    push(0);        // SAVEPC
    push(0);        // INT.SYS
    push((ipr[0x13] << 29) | (6 << 16) | ipr[cpuid]);
    push(0x18);
  };
  // The KA7AA console calibrates its millisecond delay at 13,000 SOBGTRs.
  // Use that rate for cached instructions. ICR counts microseconds, while
  // TODR and the watch advance together every 10 ms (Tables 2-49, 2-50).
  auto advance_clock = [&]() {
    if (++clock_phase % instructions_per_us == 0 && (ipr[iccs] & 1))
      tick_interval();
    if (clock_phase == 10000 * instructions_per_us) {
      if (ipr[todr]) ++ipr[todr]; // Writing zero stops TODR (Table 2-50).
      clock_phase = 0;
      if (module->tick_console()) halt_pending = true;
    }
  };
  u32 saved[16]{}, saved_flags = 0;
  bool restartable = false;
  for (; budget; --budget, ++count) try {
    if (!interactive && count > limit)
      FAILURE_1(NotImplemented, "SROM instruction limit at %08X", pc);
    restartable = false;
    if (console_start) {
      if (module->lsb_reset) return;
      // Finish a shared store after its data has reached the cache, before
      // the next instruction can invalidate the tag or change MDRA.
      if (!broadcasts.empty()) publish_stores();
      // HALT_H is sampled at an instruction boundary even at IPL 1F.
      advance_clock();
      if (halt_pending) {
        halt_pending = false;
        enter_console(pc, 2, count); // ERR_HLTPIN
        continue;
      }
      if (csr_error_delay && !--csr_error_delay) hard_error = true;
      if ((ipr[ecr] & 0x3f0000) == 0x130000) {
        // KA7AA has an 11 ns CPU cycle. Preserve fractional cycles.
        constexpr unsigned divisor = 11 * instructions_per_us;
        cycle_phase += 1000;
        counters[0] += u16(cycle_phase / divisor);
        cycle_phase %= divisor;
        ++counters[1];
        if ((counters[0] & 0x8000) && ipr[ipl] < 0x1b) drain_counters();
      }
      const unsigned irq = ipr[ipl] < 0x17 ? module->console_irq() : 0;
      if (ipr[ipl] < 0x1d && (hard_error || module->console_hard_error())) {
        hard_error = false;
        enter_vector(0x60, 0x1d);
      } else if (soft_error && ipr[ipl] < 0x1a) {
        soft_error = false;
        enter_vector(0x54, 0x1a);
      } else if (irq == 0x17) {
        enter_vector(0xdc, irq);
      } else if (interval_request && ipr[ipl] < 0x16) {
        interval_request = false;
        enter_vector(0xc0, 0x16);
      } else if (irq > ipr[ipl]) {
        enter_vector(0xd0 + 4 * (irq - 0x14), irq);
      } else if (ipr[sisr] && ipr[ipl] < 15) {
        // Dispatch the highest pending software level above the current IPL.
        for (unsigned sw = 15; sw > ipr[ipl]; --sw) {
          if (!(ipr[sisr] & (1u << sw))) continue;
          ipr[sisr] &= ~(1u << sw);
          enter_vector(0x80 + 4 * sw, sw);
          break;
        }
      }
    }
    // Both the watch RAM shortcut and the full diagnostics rejoin here.
    if (trace_boot && !console_start && pc == 0xa6e) {
      printf("%%SYS-I-SROM: PC=%08X R0=%08X R5=%08X R7=%08X R8=%08X "
             "R10=%08X R11=%08X instructions=%u\n",
             pc, r[0], r[5], r[7], r[8], r[10], r[11], count - 1);
    }
    // The console deliberately enables VIC lines with bad parity.
    // Latch the first error and freeze VMAR until ICSR.LOCK is cleared
    // (EK-KA7AA-TM, Tables 2-18 to 2-21 and section 9.4).
    if (console_start && (ipr[icsr] & 5) == 1) {
      const u32 tag = tags[(pc >> 5) & 63];
      const unsigned q = (pc >> 3) & 3;
      if ((tag & (1u << q)) && !((tag ^ pc) & 0xfffff800)) {
        const unsigned word = (pc & 0x7f8) >> 2;
        const bool bad_tag = std::bitset<32>(tag & 0xfffff900).count() & 1;
        const bool bad_data = std::bitset<32>(data[word] ^ data[word + 1] ^
                                              ((tag >> (q + 4)) & 1)).count() & 1;
        if (bad_tag || bad_data) {
          ipr[icsr] |= (bad_tag ? 0x10 : 8) | 4;
          ipr[vmar] = pc & ~7u;
          soft_error = true;
          machine_check(pc, 0, pc);
          continue;
        }
      }
    }
    read_address = no_write;
    // Autoincrement and autodecrement addressing may have changed several
    // registers by the time a later specifier faults.
    if (ipr[mapen]) {
      std::copy_n(r, 16, saved);
      saved_flags = status();
      restartable = true;
    }
    const u32 start = pc;
    op = fetch();
    auto store = [&](Operand dst, u32 result, unsigned bytes = 4) {
      set_nz(bytes == 1 ? s8(result) : bytes == 2 ? s16(result) : s32(result));
      if (dst.word) {
        const u32 mask = ~0u >> (32 - 8 * bytes);
        *dst.word = (*dst.word & ~mask) | (result & mask);
        return;
      }
      if (dst.ram) {
        for (unsigned i = 0; i < bytes; ++i)
          write_byte(dst.port + i, u8(result >> (8 * i)));
        return;
      }
      if (absent_csr(dst.port)) {
        // An unconfirmed CSR write reports an asynchronous hard error.
        // Approximate the posted write latency with one timer quantum.
        module->latch_nxae(gbus(dst.port), true);
        if (!csr_error_delay) csr_error_delay = instructions_per_us;
        return;
      }
      if (bytes < 4 && longword_csr(dst.port)) {
        // Keep LCNR's writable bits, without acknowledging reset or
        // error status in lanes outside the store.
        if (lcnr(dst.port)) dst.original &= 0x20000001;
        const unsigned shift = 8 * (dst.port & 3);
        const u32 mask = (~0u >> (32 - 8 * bytes)) << shift;
        result = (dst.original & ~mask) | ((result << shift) & mask);
        dst.port &= ~3u;
      }
      system.WriteMem(gbus(dst.port), 32, result, nullptr);
      if (dst.port != led_port) return;
      const auto leds = unsigned(system.ReadMem(gbus(dst.port), 32, nullptr));
      if (leds != u8(result)) FAILURE(System, "Ruby LED readback mismatch");
      if (trace_boot) {
        printf("%%SYS-I-SROM: PC=%08X LEDs[%08X]=%02X next=%08X instructions=%u cpu=%u\n",
               start, dst.port, leds, pc, count, module->node_id());
      }
    };
    u32 value;
    switch (op) {
    case 0x00: // HALT
      enter_console(start, 6, count); // ERR_HLTINS
      continue;
    case 0x01: continue; // NOP
    case 0x07: { // SVPCTX
      const u32 pcb = ipr[pcbb];
      *cache_word(pcb + 0x48, 4, true) = pop();
      *cache_word(pcb + 0x4c, 4, true) = pop();
      if (!interrupt_stack) {
        ipr[ksp] = sp;
        sp = ipr[isp];
        interrupt_stack = true;
        if (!ipr[ipl]) ipr[ipl] = 1;
      }
      for (unsigned i = 0; i < 4; ++i)
        *cache_word(pcb + 4 * i, 4, true) = ipr[i];
      for (unsigned i = 0; i < 14; ++i)
        *cache_word(pcb + 0x10 + 4 * i, 4, true) = r[i];
      continue;
    }
    case 0x06: { // LDPCTX leaves the return frame on the new kernel stack.
      const u32 pcb = ipr[pcbb];
      invalidate(false);
      if (interrupt_stack) ipr[isp] = sp;
      interrupt_stack = false;
      for (unsigned i = 0; i < 4; ++i)
        ipr[i] = *cache_word(pcb + 4 * i, 4, false);
      for (unsigned i = 0; i < 14; ++i)
        r[i] = *cache_word(pcb + 0x10 + 4 * i, 4, false);
      ipr[0x08] = *cache_word(pcb + 0x50, 4, false);
      const u32 p0lr = *cache_word(pcb + 0x54, 4, false);
      ipr[0x09] = p0lr & 0x3fffff;
      ipr[0x13] = (p0lr >> 24) & 7; // ASTLVL
      ipr[0x0a] = *cache_word(pcb + 0x58, 4, false);
      const u32 p1lr = *cache_word(pcb + 0x5c, 4, false);
      ipr[0x0b] = p1lr & 0x3fffff;
      write_ipr(pme, p1lr >> 31);
      sp = ipr[ksp];
      push(*cache_word(pcb + 0x4c, 4, false));
      push(*cache_word(pcb + 0x48, 4, false));
      continue;
    }
    case 0xbc: case 0xbd: case 0xbe: case 0xbf: { // CHMK, CHME, CHMS, CHMU
      const s16 code = s16(source(2));
      if (interrupt_stack) FAILURE(NotImplemented, "CHM on interrupt stack");
      // Check the entire CHM frame before changing mode. A page fault on
      // the destination stack must restart from the caller's stack and PSL.
      const unsigned target = std::min<unsigned>(mode, op & 3);
      const u32 top = target == mode ? sp : ipr[target];
      translate(top - 1, true, target);
      translate(top - 12, true, target);
      enter_vector(0x40 + 4 * (op & 3), ipr[ipl]);
      push(code);
      continue;
    }
    case 0xba: case 0xbb: { // POPR, PUSHR
      const u32 mask = source(2) & 0x7fff;
      // V07 times a two-microsecond interval around PUSHR/POPR.
      // Charge each stack transfer in addition to decoding the mask.
      if (console_start)
        for (u32 bits = mask; bits; bits &= bits - 1) advance_clock();
      if (op == 0xbb) {
        for (int i = 14; i >= 0; --i)
          if (mask & (1u << i)) push(r[i]);
      } else {
        for (int i = 0; i <= 14; ++i)
          if (mask & (1u << i)) r[i] = pop();
      }
      continue;
    }
    case 0x10: case 0x30: { // BSBB, BSBW
      const s32 offset = op == 0x10 ? s8(fetch()) : s16(immediate(2));
      push(pc);
      pc += offset;
      continue;
    }
    case 0x02: { // REI
      const u32 resume = pop();
      const u32 psl = pop();
      const bool resume_is = psl & 0x04000000;
      if ((psl & 0xf8000000) || (resume_is && !interrupt_stack))
        FAILURE_1(NotImplemented, "Console REI with PSL %08X", psl);
      previous_mode = (psl >> 22) & 3;
      switch_stack((psl >> 24) & 3, resume_is);
      ipr[ipl] = (psl >> 16) & 31;
      set_psw(psl);
      // Deliver a pending asynchronous system trap via software IPL 2
      // when returning to a sufficiently unprivileged process mode.
      if (!resume_is && ipr[ipl] < 2 && ipr[0x13] <= mode) ipr[sisr] |= 1u << 2;
      halted_ksp.reset(); // End of the console entry prologue.
      next_byte = 0; // REI synchronizes the instruction stream.
      pc = resume;
      continue;
    }
    case 0xfa: case 0xfb: { // CALLG, CALLS
      const bool stack_args = op == 0xfb;
      const u32 arg = stack_args ? source() : effective(fetch(), 1, false);
      const u32 target = effective(fetch(), 1, false);
      const u32 resume = pc;
      pc = target;
      const u32 mask = immediate(2);
      if (mask & 0x3000) FAILURE_1(NotImplemented, "Console entry mask %04X", mask);
      if (stack_args) push(arg);
      const u32 args = stack_args ? sp : arg;
      const u32 frame = (sp << 30) | (stack_args ? 0x20000000 : 0);
      sp &= ~3u;
      for (int i = 11; i >= 0; --i)
        if (mask & (1u << i)) push(r[i]);
      push(resume);
      push(fp);
      push(ap);
      push(frame | ((mask & 0xfff) << 16) | psw);
      push(0);
      fp = sp;
      ap = args;
      psw = (mask >> 8) & 0xc0;
      negative = zero = overflow = carry = false;
      continue;
    }
    case 0x04: { // RET
      sp = fp + 4;
      const u32 frame = pop();
      ap = pop();
      fp = pop();
      pc = pop();
      for (int i = 0; i < 12; ++i)
        if (frame & (0x10000u << i)) r[i] = pop();
      sp += frame >> 30;
      if (frame & 0x20000000) {
        const u32 argc = pop();
        sp += 4 * u8(argc);
      }
      set_psw(frame);
      continue;
    }
    case 0x9f: case 0x3f: case 0xdf: case 0x7f: case 0xdd: { // PUSHAB/W/L/Q, PUSHL
      const unsigned bytes = op == 0x9f ? 1 : op == 0x3f ? 2 : op == 0xdf ? 4 : 8;
      const u32 data = op == 0xdd ? source() : effective(fetch(), bytes, false);
      push(data);
      set_nz(s32(data));
      continue;
    }
    case 0x5c: case 0x5d: case 0x5e: case 0x5f: { // INSQHI/TI, REMQHI/TI
      const bool remove = op & 2, tail = op & 1;
      u32 entry = remove ? 0 : effective(fetch(), 1, true);
      const u32 head = effective(fetch(), 8, true);
      const unsigned dst = remove ? fetch() : 0;
      const bool reg = dst >= 0x50 && dst < 0x5f;
      const u32 result = remove && !reg ? effective(dst, 4, true) : 0;
      // Check the guest interlock and validate all
      // links before writing any of the self-relative displacements.
      if ((head | entry) & 7 || (!remove && entry == head)) {
        pc = start;
        enter_vector(0x18, ipr[ipl]);
        continue;
      }
      const u32 forward = *virtual_word(head, 4, true);
      if (forward & 1) {
        negative = zero = false;
        overflow = remove;
        carry = true;
        continue;
      }
      const u32 end = head + (tail ? deferred(head + 4) : forward);
      u32 prev = tail ? end : head, next = tail ? head : end;
      if (remove) {
        entry = end;
        if (tail) prev = entry + deferred(entry + 4);
        else next = entry + deferred(entry);
        if (!reg) check_long_write(result);
      } else translate(entry, true);
      if ((prev | next) & 7) {
        pc = start;
        enter_vector(0x18, ipr[ipl]);
        continue;
      }
      translate(prev, true);
      translate(next + 4, true);
      if (!remove) {
        *virtual_word(entry, 4, true) = next - entry;
        *virtual_word(entry + 4, 4, true) = prev - entry;
      }
      *virtual_word(prev, 4, true) = (remove ? next : entry) - prev;
      *virtual_word(next + 4, 4, true) = (remove ? prev : entry) - next;
      if (remove) {
        if (reg) r[dst & 15] = entry;
        else store(memory_operand(result, 4, true), entry);
      }
      negative = carry = false;
      zero = prev == next;
      overflow = remove && !forward;
      continue;
    }
    case 0x0c: case 0x0d: { // PROBER, PROBEW
      const unsigned requested = std::max<unsigned>(mode, source(1) & 3);
      const u32 length = u16(source(2));
      const u32 base = effective(fetch(), 1, false);
      try {
        translate(base, op == 0x0d, requested, true);
        translate(base + length - 1, op == 0x0d, requested, true);
        zero = false;
      } catch (const MemoryFault& fault) {
        if (fault.vector != 0x20) throw; // Process page table is paged out.
        lookup(fault.va) = {};
        zero = true;
      }
      negative = carry = overflow = false;
      continue;
    }
    case 0x0f: { // REMQUE
      const u32 entry = effective(fetch(), 1, false);
      const auto dst = location(fetch(), true);
      const u32 next = deferred(entry);
      const u32 prev = deferred(entry + 4);
      if (dst.ram) check_long_write(dst.port);
      if (entry != prev) {
        check_long_write(prev);
        check_long_write(next + 4);
        write_long(prev, next);
        write_long(next + 4, prev);
      }
      store(dst, entry);
      negative = s32(next) < s32(prev);
      zero = next == prev;
      overflow = entry == prev;
      carry = next < prev;
      continue;
    }
    case 0x0e: { // INSQUE
      const u32 entry = effective(fetch(), 1, false);
      const u32 prev = effective(fetch(), 1, false);
      const u32 next = deferred(prev);
      check_long_write(entry);
      check_long_write(entry + 4);
      check_long_write(next + 4);
      check_long_write(prev);
      write_long(entry, next);
      write_long(entry + 4, prev);
      write_long(next + 4, entry);
      write_long(prev, entry);
      negative = s32(next) < s32(prev);
      zero = next == prev;
      overflow = false;
      carry = next < prev;
      continue;
    }
    case 0x11: branch(true); continue;               // BRB
    case 0x12: branch(!zero); continue;              // BNEQ
    case 0x13: branch(zero); continue;               // BEQL
    case 0x14: branch(!negative && !zero); continue; // BGTR
    case 0x15: branch(negative || zero); continue;   // BLEQ
    case 0x16: { // JSB
      const u32 target = effective(fetch(), 1, false);
      push(pc);
      pc = target;
      continue;
    }
    case 0x05: pc = pop(); continue; // RSB
    case 0x17: { // JMP
      const unsigned spec = fetch();
      if (console_start) {
        pc = effective(spec, 1, false);
        continue;
      }
      if (spec < 0x60 || spec >= 0x6f)
        FAILURE_2(NotImplemented, "SROM JMP operand %02X at %08X", spec, start);
      pc = r[spec & 15];
      console_start = count;
      limit = count + 120000000 * instructions_per_us;
      recovery_console = r[8] == 1;
      interactive = module->begin_console();
      if (trace_boot) {
        printf("%%SYS-I-SROM: PC=%08X JMP (R%u) next=%08X R0=%08X R5=%08X "
               "R8=%08X R10=%08X R11=%08X GROM reads=%u instructions=%u\n",
               start, spec & 15, pc, r[0], r[5], r[8], r[10], r[11], grom_reads, count);
      } else if (module->node_id() == 0) {
        printf("%%SYS-I-SROM: Ruby starting console firmware\n");
      }
      continue;
    }
    case 0x18: branch(!negative); continue;          // BGEQ
    case 0x1a: branch(!carry && !zero); continue;    // BGTRU
    case 0x19: branch(negative); continue;           // BLSS
    case 0x1b: branch(carry || zero); continue;       // BLEQU
    case 0x1d: branch(overflow); continue;           // BVS
    case 0x1f: branch(carry); continue;              // BCS
    case 0x1c: branch(!overflow); continue;           // BVC
    case 0x1e: branch(!carry); continue;              // BCC
    case 0x08: case 0x09: // CVTPS, CVTSP
    case 0x20: case 0x21: case 0x22: case 0x23: // ADDP4/6, SUBP4/6
    case 0x25: case 0x37: // MULP, CMPP4
    case 0x34: case 0x35: // MOVP, CMPP3
    case 0x36: case 0xf9: // CVTPL, CVTLP
    case 0x24: case 0x26: // CVTPT, CVTTP
    case 0x2e: case 0x2f: // MOVTC, MOVTUC
    case 0x0b: case 0x27: case 0x38: case 0x39: { // CRC, DIVP, EDITPC, MATCHC
      // Emulation start (CPU manual, figure 2-13). The instruction
      // trap supplies decoded specifiers and both PCs to the OS.
      u32 args[8]{};
      auto address = [&]() { return effective(fetch(), 1, false); };
      if (op == 0x2e || op == 0x2f) {
        args[0] = u16(source(2));
        args[1] = address();
        args[2] = u8(source(1));
        args[3] = address();
        args[4] = u16(source(2));
        args[5] = address();
      } else if (op == 0xf9) {
        args[0] = source();
        args[1] = u16(source(2));
        args[2] = address();
      } else if (op >= 0x34 && op <= 0x36) {
        args[0] = u16(source(2));
        args[1] = address();
        const unsigned spec = fetch();
        // CVTPL passes a complemented register number or the destination VA.
        const bool reg = op == 0x36 && spec >= 0x50 && spec < 0x5f;
        args[2] = reg ? ~(spec & 15u) : effective(spec, op == 0x36 ? 4 : 1, op == 0x36);
      } else if (op == 0x24 || op == 0x26) {
        args[0] = u16(source(2));
        args[1] = address();
        args[2] = address(); // Translation table
        args[3] = u16(source(2));
        args[4] = address();
      } else if (op == 0x0b) {
        args[0] = address();
        args[1] = source();
        args[2] = u16(source(2));
        args[3] = address();
      } else {
        args[0] = u16(source(2));
        args[1] = address();
        args[2] = op == 0x38 ? address() : u16(source(2));
        args[3] = address();
        if (op >= 0x21 && op <= 0x27 && (op & 1)) {
          args[4] = u16(source(2));
          args[5] = address();
        }
      }
      enter_vector(0xc8, ipr[ipl]);
      for (int i = 7; i >= 0; --i) push(args[i]);
      push(start);
      push(op);
      continue;
    }
    case 0x3a: case 0x3b: { // LOCC, SKPC
      const u8 match = u8(source(1));
      const u16 length = u16(source(2));
      const u32 base = effective(fetch(), 1, false);
      unsigned i = 0;
      while (i < length && (read_byte(base + i) == match) == (op == 0x3b)) ++i;
      r[0] = length - i;
      r[1] = base + i;
      set_nz(r[0]);
      carry = false;
      continue;
    }
    case 0x2a: case 0x2b: { // SCANC, SPANC
      const u32 length = u16(source(2));
      const u32 base = effective(fetch(), 1, false);
      const u32 table = effective(fetch(), 1, false);
      const u8 mask = u8(source(1));
      u32 i = 0;
      while (i < length && bool(read_byte(table + read_byte(base + i)) & mask) == (op == 0x2b))
        ++i;
      r[0] = length - i;
      r[1] = base + i;
      r[2] = 0;
      r[3] = table;
      set_nz(r[0]);
      carry = false;
      continue;
    }
    case 0x29: case 0x2d: { // CMPC3, CMPC5
      const u32 first = u16(source(2));
      const u32 left = effective(fetch(), 1, false);
      const u8 fill = op == 0x2d ? u8(source(1)) : 0;
      const u32 second = op == 0x2d ? u16(source(2)) : first;
      const u32 right = effective(fetch(), 1, false);
      // Only advance real string bytes. The first mismatch remains
      // unconsumed, and a zero-length operand never reads memory.
      r[0] = first;
      r[1] = left;
      r[2] = second;
      r[3] = right;
      u8 a = 0, b = 0;
      while (r[0] || r[2]) {
        a = r[0] ? read_byte(r[1]) : fill;
        b = r[2] ? read_byte(r[3]) : fill;
        if (a != b) break;
        if (r[0]) { --r[0]; ++r[1]; }
        if (r[2]) { --r[2]; ++r[3]; }
      }
      negative = s8(a) < s8(b);
      zero = a == b;
      overflow = false;
      carry = a < b;
      continue;
    }
    case 0x28: case 0x2c: { // MOVC3, MOVC5
      const u32 length = u16(source(2));
      const u32 src = effective(fetch(), 1, false);
      const u8 fill = op == 0x2c ? u8(source(1)) : 0;
      const u32 size = op == 0x2c ? u16(source(2)) : length;
      const u32 dst = effective(fetch(), 1, true);
      const u32 copy = length < size ? length : size;
      for (u32 i = 0; i < copy; ++i) {
        const u32 offset = dst > src ? copy - i - 1 : i;
        write_byte(dst + offset, read_byte(src + offset));
      }
      for (u32 i = copy; i < size; ++i) write_byte(dst + i, fill);
      r[0] = length - copy;
      r[1] = src + copy;
      r[2] = r[4] = r[5] = 0;
      r[3] = dst + size;
      negative = s16(length) < s16(size);
      zero = length == size;
      overflow = false;
      carry = length < size;
      continue;
    }
    case 0x31: branch(true, true); continue;         // BRW
    case 0x9d: case 0x3d: case 0xf1: { // ACBB, ACBW, ACBL
      const unsigned bytes = op == 0x9d ? 1 : op == 0x3d ? 2 : 4;
      auto extend = [&](u32 x) { return bytes == 1 ? s8(x) : bytes == 2 ? s16(x) : s32(x); };
      const s32 limit = extend(source(bytes));
      const s32 step = extend(source(bytes));
      const auto index = location(fetch(), true, bytes);
      const u32 old = load(index, bytes);
      const u32 sum = old + u32(step);
      const s32 next = extend(sum);
      store(index, sum, bytes);
      overflow = ((old ^ sum) & (u32(step) ^ sum) & (1u << (bytes * 8 - 1))) != 0;
      branch(step < 0 ? next >= limit : next <= limit, true);
      continue;
    }
    case 0xea: case 0xeb: { // FFS, FFC
      const u32 pos = source();
      const u32 width = u8(source(1));
      const unsigned spec = fetch();
      const bool reg = spec >= 0x50 && spec < 0x5f;
      if (width > 32 || (reg && width && (pos > 31 || width > 32 - pos)))
        FAILURE(NotImplemented, "Console find-bit field");
      const u32 base = reg ? 0 : effective(spec, 1, false);
      u32 offset = 0;
      for (; offset < width; ++offset) {
        const u32 bit = pos + offset;
        const u32 bits = reg ? r[spec & 15] : read_byte(base + (s32(bit) >> 3));
        if (((bits >> (reg ? bit : bit & 7)) & 1) == (op == 0xea)) break;
      }
      store(location(fetch(), true), pos + offset);
      zero = offset == width;
      negative = carry = false;
      continue;
    }
    case 0xec: case 0xed: // CMPV, CMPZV
    case 0xee: case 0xef: case 0xf0: { // EXTV, EXTZV, INSV
      const bool insert = op == 0xf0;
      u32 data = insert ? source() : 0;
      const s32 pos = s32(source());
      const unsigned width = u8(source(1));
      const unsigned spec = fetch();
      const bool reg = spec >= 0x50 && spec < 0x5f;
      // Register fields may extend into the next register, but never PC.
      const unsigned rn = spec & 15;
      if (width > 32 || (reg && width && (u32(pos) >= 32 || (rn == 14 && pos + width > 32))))
        FAILURE(NotImplemented, "Console bit field");
      const u32 base = reg ? 0 : effective(spec, 1, insert);
      // Read a device register just once, including for a multibit field.
      if (!reg && width && translate(base + (pos >> 3), insert) >= 0xf0000000) {
        const u32 addr = base + (pos >> 3);
        const unsigned shift = (addr & 3) * 8 + (pos & 7);
        if (width + shift > 32) FAILURE(NotImplemented, "Console split I/O field");
        const u32 mask = ~0u >> (32 - width);
        const u32 old = load(memory_operand(addr & ~3u, 4, false));
        if (insert) {
          const auto dst = memory_operand(addr & ~3u, 4, true);
          const u32 next = (old & ~(mask << shift)) | ((data & mask) << shift);
          system.WriteMem(gbus(dst.port), 32, next, nullptr);
          continue;
        }
        data = (old >> shift) & mask;
      } else {
        for (unsigned i = 0; i < width; ++i) {
          const u32 bit = u32(pos) + i;
          const u32 mask = 1u << (bit & (reg ? 31 : 7));
          const u32 addr = base + (s32(bit) >> 3);
          const u32 old = reg ? r[rn + (bit >> 5)] : read_byte(addr);
          if (!insert) {
            if (old & mask) data |= 1u << i;
            continue;
          }
          const u32 next = (data & (1u << i)) ? old | mask : old & ~mask;
          if (reg) r[rn + (bit >> 5)] = next;
          else write_byte(addr, u8(next));
        }
      }
      if (insert) continue;
      value = !(op & 1) && width ? u32(s32(data << (32 - width)) >> (32 - width)) : data;
      if (op == 0xec || op == 0xed) {
        const u32 other = source();
        zero = value == other;
        negative = s32(value) < s32(other);
        carry = value < other;
        overflow = false;
        continue;
      }
      break;
    }
    case 0xf4: case 0xf5: { // SOBGEQ, SOBGTR
      const auto dst = location(fetch(), true);
      const u32 next = load(dst) - 1;
      store(dst, next);
      overflow = next == 0x7fffffff;
      branch(op == 0xf4 ? s32(next) >= 0 : s32(next) > 0);
      continue;
    }
    case 0xe8: case 0xe9: { // BLBS, BLBC
      const u32 data = source();
      branch((data & 1) != (op & 1));
      continue;
    }
    case 0xf2: case 0xf3: { // AOBLSS, AOBLEQ
      const s32 limit = s32(source());
      const auto index = location(fetch(), true);
      const s32 next = s32(load(index) + 1);
      store(index, u32(next));
      overflow = next == s32(0x80000000);
      branch(op == 0xf2 ? next < limit : next <= limit);
      continue;
    }
    case 0x80: case 0x81: case 0x82: case 0x83: // ADDB2/3, SUBB2/3
    case 0xa0: case 0xa1: case 0xa2: case 0xa3: { // ADDW2/3, SUBW2/3
      const bool subtract = op & 2;
      const unsigned bytes = op < 0xa0 ? 1 : 2;
      const u32 mask = bytes == 1 ? 0xff : 0xffff;
      const u32 first = source(bytes) & mask;
      u32 second = (op & 1) ? source(bytes) & mask : 0;
      const auto dst = location(fetch(), true, bytes);
      if (!(op & 1)) second = load(dst, bytes) & mask;
      const u32 result = subtract ? second - first : second + first;
      store(dst, result, bytes);
      const u32 sign = (mask + 1) >> 1;
      overflow = ((second ^ result) & (first ^ (subtract ? second : result)) & sign) != 0;
      carry = subtract ? second < first : result > mask;
      check_integer_overflow();
      continue;
    }
    case 0xc0: case 0xc1: case 0xc2: case 0xc3: // ADDL2/3, SUBL2/3
    case 0xd8: case 0xd9: { // ADWC, SBWC
      const bool extended = op >= 0xd8;
      const bool three = !extended && (op & 1);
      const bool subtract = op & (extended ? 1 : 2);
      const unsigned incoming = extended && carry;
      const u32 first = source();
      u32 second = three ? source() : 0;
      const auto dst = location(fetch(), true);
      if (!three) second = load(dst);
      // The checksum folds signed overflow back into the next addition.
      const s64 delta = s64(s32(first)) + incoming;
      const s64 result = s32(second) + (subtract ? -delta : delta);
      store(dst, u32(result));
      overflow = result != s32(result);
      const u64 operand = u64(first) + incoming;
      carry = subtract ? second < operand : second + operand > 0xffffffffu;
      check_integer_overflow();
      continue;
    }
    case 0xc8: case 0xca: case 0xcc: { // BISL2, BICL2, XORL2
      const u32 operand = source();
      const auto dst = location(fetch(), true);
      const u32 target = load(dst);
      store(dst, op == 0xc8 ? target | operand : op == 0xca ? target & ~operand : target ^ operand);
      continue;
    }
    case 0x50: case 0x70: case 0x51: case 0x71: case 0x73: { // MOVF/D, CMPF/D, TSTD
      const bool single = op < 0x60;
      const u64 bits = float_bits(single);
      if (op & 1) {
        const u64 second = op == 0x73 ? 0 : float_bits(single);
        zero = bits == second;
        negative = (bits & second) >> 63 ? bits > second : s64(bits) < s64(second);
        overflow = carry = false;
      } else {
        const u64 raw = SWAP_VAXG(bits);
        if (single) store(location(fetch(), true), u32(raw));
        else {
          auto* dst = quad(fetch(), true);
          store_quad(dst, raw);
        }
        set_nz(s64(bits));
      }
      continue;
    }
    case 0xff: // BUGW/BUGL fault at the prefix. OpenVMS reads the inline identifier.
    // Unsupported floating instructions fault before consuming operands.
    case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f:
    case 0x52: case 0x53: case 0x54: case 0x55:
    case 0x67: case 0x68: case 0x69: case 0x6b: case 0x6c: case 0x6d: case 0x6f:
    case 0x72: case 0x74: case 0x75: case 0x76:
      pc = start;
      enter_vector(0x10, ipr[ipl]);
      continue;
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
    case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65:
    case 0xfd: { // F/D arithmetic and extended G operations
      const unsigned code = op == 0xfd ? fetch() : op;
      const bool g = op == 0xfd;
      const bool single = !g && op < 0x60;
      if (g && ((code >= 0x40 && code <= 0x56 && code != 0x41 && code != 0x45 &&
                 code != 0x47 && code != 0x4c && code != 0x50) ||
                (code >= 0x60 && code <= 0x76) || (code >= 0x7c && code <= 0x7f) ||
                code == 0x32 || code == 0x33 || code == 0x98 || code == 0xf6 || code == 0xf7)) {
        pc = start;
        enter_vector(0x10, ipr[ipl]);
        continue;
      }
      if (g && code == 0x50) { // MOVG
        const u64 bits = float_bits(false, true);
        store_quad(quad(fetch(), true), SWAP_VAXG(bits));
        set_nz(s64(bits));
        continue;
      }
      if (!(ipr[ecr] & 2)) {
        pc = start;
        enter_vector(0x10, ipr[ipl]); // Floating point disabled
        continue;
      }
      if (g && code != 0x41 && code != 0x45 && code != 0x47 && code != 0x99 && code != 0x4c)
        FAILURE_2(NotImplemented, "Console extended opcode %02X at %08X", code, start);
      auto read_float = [&](bool short_real) {
        return unpack(float_bits(short_real, g && !short_real), g && !short_real);
      };
      if (g && (code == 0x99 || code == 0x4c)) { // CVTFG, CVTBG
        Floating input{};
        if (code == 0x99) input = read_float(true);
        else {
          const int byte = s8(source(1));
          input = {u64(byte < 0 ? -byte : byte), 63, byte < 0};
          while (input.fraction && input.fraction < half) {
            input.fraction <<= 1;
            --input.exponent;
          }
        }
        u64 bits;
        pack(input, 53, bits);
        const u64 raw = SWAP_VAXG(bits);
        auto* dst = quad(fetch(), true);
        store_quad(dst, raw);
        set_nz(s64(bits));
        carry = false;
        continue;
      }
      const Floating first = read_float(single);
      Floating second{};
      Operand target{};
      u32* pair = nullptr;
      if (code & 1) second = read_float(single);
      if (single) {
        target = location(fetch(), true);
        if (!(code & 1)) {
          const u64 raw = load(target);
          second = unpack(SWAP_VAXG(raw), false);
        }
      } else {
        pair = quad(fetch(), true);
        if (!(code & 1)) {
          const u64 raw = pair[0] | (u64(pair[1]) << 32);
          second = unpack(SWAP_VAXG(raw), g);
        }
      }
      unsigned fault = 0;
      Floating result{};
      switch (code & 6) {
      case 0: result = add_float(second, first); break;
      case 2: result = add_float(second, {first.fraction, first.exponent, !first.sign}); break;
      case 4: result = multiply(second, first); break;
      case 6:
        if (first.fraction) result = divide(second, first);
        else fault = 9;
        break;
      }
      u64 bits = 0;
      if (!fault) fault = pack(result, single ? 24 : g ? 53 : 56, bits);
      if (fault == 10 && !(psw & 0x40)) fault = 0;
      if (fault) {
        pc = start;
        enter_vector(0x34, ipr[ipl]);
        push(fault);
        continue;
      }
      const u64 raw = SWAP_VAXG(bits);
      if (single) store(target, u32(raw));
      else store_quad(pair, raw);
      set_nz(s64(bits));
      carry = false;
      continue;
    }
    case 0x48: { // CVTFB
      const Floating input = unpack(float_bits(true), false);
      const u64 magnitude = input.exponent <= 0 || input.exponent > 63 ? 0 :
                            input.fraction >> (63 - input.exponent);
      store(location(fetch(), true, 1), input.sign ? 0u - u32(magnitude) : u32(magnitude), 1);
      carry = false;
      overflow = input.exponent > 63 || magnitude > (input.sign ? 128u : 127u);
      check_integer_overflow();
      continue;
    }
    case 0x56: case 0x6e: case 0x66: case 0x6a: { // CVTFD, CVTLD, DIVD2, CVTDL
      // D-floating has a 56-bit significand. Keep all its bits during the
      // console's clock calculation, using VAX word order at the operands.
      constexpr u64 hidden = U64(1) << 55;
      auto read_d = [](const u32* pair) {
        const u64 bits = pair[0] | (u64(pair[1]) << 32);
        return SWAP_VAXG(bits);
      };
      u64 bits = 0;
      u32* dst;
      if (op == 0x56) {
        bits = float_bits(true); // F has the same exponent and 32 fewer fraction bits.
        dst = quad(fetch(), true);
      } else if (op == 0x6e) {
        const s32 input = s32(source());
        if (input) {
          u64 magnitude = input < 0 ? u64(-s64(input)) : u64(input);
          unsigned exp = 129 + 55;
          while (magnitude < hidden) { magnitude <<= 1; --exp; }
          bits = (u64(input < 0) << 63) | (u64(exp) << 55) | (magnitude - hidden);
        }
        dst = quad(fetch(), true);
      } else {
        const u64 src = float_bits(false);
        const int exp = u8(src >> 55);
        const u64 fraction = hidden | (src & (hidden - 1));
        if (op == 0x6a) {
          if (exp > 160) FAILURE(NotImplemented, "Console CVTDL overflow");
          const u64 magnitude = exp < 129 ? 0 : fraction >> (184 - exp);
          const s64 result = src >> 63 ? -s64(magnitude) : s64(magnitude);
          store(location(fetch(), true), u32(result));
          overflow = result != s32(result);
          carry = false;
          continue;
        }
        if (!exp) FAILURE(NotImplemented, "Console DIVD2 zero divisor");
        dst = quad(fetch(), true);
        const u64 dividend = read_d(dst);
        if (pack(divide(unpack(dividend, false), unpack(src, false)), 56, bits))
          FAILURE(NotImplemented, "Console DIVD2 exponent");
      }
      const u64 raw = SWAP_VAXG(bits);
      store_quad(dst, raw);
      set_nz(s64(bits));
      carry = false;
      continue;
    }
    case 0x78: { // ASHL
      const int amount = s8(source(1));
      const u64 input = u64(s32(source()));
      const u32 result = u32(shift(input, amount));
      store(location(fetch(), true), result);
      // A left shift overflows if sign extension cannot recover the input.
      overflow = amount > 0 && shift(u64(s32(result)), -amount) != input;
      carry = false;
      check_integer_overflow();
      continue;
    }
    case 0x7a: { // EMUL
      const s64 first = s32(source());
      const s64 product = first * s32(source());
      const s64 result = product + s32(source());
      auto* dst = quad(fetch(), true);
      store_quad(dst, u64(result));
      set_nz(result);
      carry = false;
      continue;
    }
    case 0x7b: { // EDIV
      const s32 divisor = s32(source());
      const auto* pair = quad(fetch(), false);
      if (!pair) {
        machine_check(start, op, ecc_address);
        continue;
      }
      const s64 dividend = s64(u64(pair[0]) | (u64(pair[1]) << 32));
      const auto quotient = location(fetch(), true);
      const auto remainder = location(fetch(), true);
      if (!divisor) FAILURE(NotImplemented, "Console EDIV by zero");
      const bool wrap = divisor == -1 && u64(dividend) == (U64(1) << 63);
      const s64 result = wrap ? dividend : dividend / divisor;
      const bool large = result != s32(result);
      const u32 q = large ? u32(dividend) : u32(result);
      store(quotient, q);
      store(remainder, large ? 0 : u32(dividend % divisor));
      set_nz(s32(q));
      overflow = large;
      carry = false;
      continue;
    }
    case 0x79: case 0x7c: case 0x7d: { // ASHQ, CLRQ, MOVQ
      u64 bits = 0;
      bool lost = false;
      if (op != 0x7c) {
        const int amount = op == 0x79 ? s8(source(1)) : 0;
        const unsigned spec = fetch();
        if (spec < 0x40) {
          bits = spec;
        } else if (spec == 0x8f) {
          bits = immediate(4);
          bits |= u64(immediate(4)) << 32;
        } else {
          const auto* src = quad(spec, false);
          if (!src) {
            machine_check(start, op, ecc_address);
            continue;
          }
          bits = u64(src[0]) | (u64(src[1]) << 32);
        }
        const u64 input = bits;
        bits = shift(input, amount);
        lost = amount > 0 && shift(bits, -amount) != input;
      }
      auto* dst = quad(fetch(), true, op == 0x7c);
      store_quad(dst, bits);
      set_nz(s64(bits));
      if (op == 0x79) {
        overflow = lost;
        carry = false;
        check_integer_overflow();
      }
      continue;
    }
    case 0x88: case 0x89: case 0x8a: case 0x8b: // BISB2/3, BICB2/3
    case 0x8c: case 0x8d: // XORB2/3
    case 0xa8: case 0xa9: case 0xaa: case 0xab: // BISW2/3, BICW2/3
    case 0xac: case 0xad: { // XORW2/3
      const unsigned bytes = op < 0xa0 ? 1 : 2;
      const u32 mask = source(bytes);
      u32 data = (op & 1) ? source(bytes) : 0;
      const auto dst = location(fetch(), true, bytes);
      if (!(op & 1)) data = load(dst, bytes);
      store(dst, (op & 4) ? data ^ mask : (op & 2) ? data & ~mask : data | mask, bytes);
      continue;
    }
    case 0xf7: { // CVTLW
      const u32 input = source();
      store(location(fetch(), true, 2), u16(input), 2);
      overflow = s32(input) != s16(input);
      carry = false;
      continue;
    }
    case 0x33: case 0x94: case 0xf6: { // CVTWB, CLRB, CVTLB
      const s32 input = op == 0x33 ? s16(source(2)) : op == 0xf6 ? s32(source()) : 0;
      const auto dst = location(fetch(), true, 1);
      store(dst, u8(input), 1);
      if (op != 0x94) {
        overflow = input != s8(input);
        carry = false;
        check_integer_overflow();
      }
      continue;
    }
    case 0x95: set_nz(s8(source(1))); carry = false; continue; // TSTB
    case 0xb4: store(location(fetch(), true, 2), 0, 2); continue; // CLRW
    case 0xb5: set_nz(s16(source(2))); carry = false; continue; // TSTW
    case 0x58: { // ADAWI
      // Interrupts are sampled only between instructions.
      u32 saved[15];
      std::copy_n(r, 15, saved);
      const u32 addend = u16(source(2));
      const auto dst = location(fetch(), true, 2);
      if (!dst.word && (dst.port & 1)) {
        // Reserved operand fault. Undo addressing side effects for restart.
        std::copy_n(saved, 15, r);
        pc = start;
        enter_vector(0x18, ipr[ipl]);
        continue;
      }
      const u32 previous = u16(load(dst, 2));
      const u32 sum = previous + addend;
      store(dst, u16(sum), 2);
      overflow = ((previous ^ sum) & (addend ^ sum) & 0x8000) != 0;
      carry = sum > 0xffff;
      check_integer_overflow();
      continue;
    }
    case 0x96: case 0x97: case 0xb6: case 0xb7: { // INCB, DECB, INCW, DECW
      const unsigned bytes = op < 0xb0 ? 1 : 2;
      const auto dst = location(fetch(), true, bytes);
      const u32 sign = bytes == 1 ? 0x80 : 0x8000;
      const u32 result = (load(dst, bytes) + ((op & 1) ? -1 : 1)) & (2 * sign - 1);
      store(dst, result, bytes);
      overflow = result == sign - (op & 1);
      carry = result == ((op & 1) ? 2 * sign - 1 : 0);
      check_integer_overflow();
      continue;
    }
    case 0x99: { // CVTBW
      value = u16(s8(source(1)));
      store(location(fetch(), true, 2), value, 2);
      carry = false;
      continue;
    }
    case 0x32: value = s16(source(2)); carry = false; break; // CVTWL
    case 0x98: value = s8(source(1)); carry = false; break; // CVTBL
    case 0x3c: value = u16(source(2)); break; // MOVZWL
    case 0x84: case 0x85: case 0xa4: case 0xa5: { // MULB2/3, MULW2/3
      const unsigned bytes = op < 0xa0 ? 1 : 2;
      const s32 first = bytes == 1 ? s8(source(1)) : s16(source(2));
      u32 second = op & 1 ? source(bytes) : 0;
      const auto dst = location(fetch(), true, bytes);
      if (!(op & 1)) second = load(dst, bytes);
      const s32 result = first * (bytes == 1 ? s8(second) : s16(second));
      store(dst, result, bytes);
      overflow = result != (bytes == 1 ? s8(result) : s16(result));
      carry = false;
      check_integer_overflow();
      continue;
    }
    case 0x90: case 0xb0: { // MOVB, MOVW
      const unsigned bytes = op == 0x90 ? 1 : 2;
      value = source(bytes);
      store(location(fetch(), true, bytes), value, bytes);
      continue;
    }
    case 0x9e: value = effective(fetch(), 1, false); break; // MOVAB
    case 0x3e: value = effective(fetch(), 2, false); break; // MOVAW
    case 0xde: value = effective(fetch(), 4, false); break; // MOVAL
    case 0x7e: value = effective(fetch(), 8, false); break; // MOVAQ
    case 0x9a: value = u8(source(1)); break; // MOVZBL
    case 0x9b: { // MOVZBW
      const u8 byte = u8(source(1));
      store(location(fetch(), true, 2), byte, 2);
      continue;
    }
    case 0x9c: { // ROTL
      const unsigned amount = source(1) & 31;
      const u32 bits = source();
      value = amount ? (bits << amount) | (bits >> (32 - amount)) : bits;
      break;
    }
    case 0x93: case 0xb3: case 0xd3: { // BITB, BITW, BITL
      const unsigned bytes = 1u << ((op - 0x93) >> 5);
      const u32 mask = source(bytes);
      const u32 bits = mask & source(bytes);
      set_nz(bytes == 1 ? s8(bits) : bytes == 2 ? s16(bits) : s32(bits));
      continue;
    }
    case 0x8f: case 0xaf: case 0xcf: { // CASEB, CASEW, CASEL
      const unsigned bytes = 1u << ((op - 0x8f) >> 5);
      const u32 mask = ~0u >> (32 - 8 * bytes);
      const u32 selector = source(bytes);
      const u32 offset = (selector - source(bytes)) & mask;
      const u32 limit = source(bytes) & mask;
      negative = bytes == 1 ? s8(offset) < s8(limit) :
                 bytes == 2 ? s16(offset) < s16(limit) : s32(offset) < s32(limit);
      zero = offset == limit;
      carry = offset < limit;
      overflow = false;
      if (offset > limit) pc += 2 * (limit + 1);
      else {
        const u32 table = pc;
        pc += 2 * offset;
        const s16 displacement = s16(immediate(2));
        pc = table + displacement;
      }
      continue;
    }
    case 0x8e: case 0xae: case 0xce: { // MNEGB, MNEGW, MNEGL
      const unsigned bytes = op == 0x8e ? 1 : op == 0xae ? 2 : 4;
      const u32 input = source(bytes) & (~0u >> (32 - 8 * bytes));
      store(location(fetch(), true, bytes), 0u - input, bytes);
      carry = input != 0;
      overflow = input == (1u << (bytes * 8 - 1));
      check_integer_overflow();
      continue;
    }
    case 0x86: case 0x87: case 0xa6: case 0xa7: // DIVB2/3, DIVW2/3
    case 0xc6: case 0xc7: { // DIVL2, DIVL3
      const unsigned bytes = op < 0xa0 ? 1 : op < 0xc0 ? 2 : 4;
      auto extend = [&](u32 x) { return bytes == 1 ? s8(x) : bytes == 2 ? s16(x) : s32(x); };
      const s32 divisor = extend(source(bytes));
      s32 dividend = op & 1 ? extend(source(bytes)) : 0;
      const auto dst = location(fetch(), true, bytes);
      if (!(op & 1)) dividend = extend(load(dst, bytes));
      const s64 result = divisor ? s64(dividend) / divisor : dividend;
      const bool invalid = !divisor || result != extend(u32(result));
      store(dst, invalid ? u32(dividend) : u32(result), bytes);
      overflow = invalid;
      carry = false;
      if (!divisor) {
        enter_vector(0x34, ipr[ipl]);
        push(2);
      } else check_integer_overflow();
      continue;
    }
    case 0xc4: { // MULL2
      const u32 factor = source();
      const auto dst = location(fetch(), true);
      store(dst, load(dst) * factor);
      continue;
    }
    case 0xc5: case 0xc9: case 0xcb: case 0xcd: {
      const u32 first = source();
      const u32 second = source();
      if (op == 0xc5) { // MULL3
        const s64 product = s64(s32(first)) * s32(second);
        store(location(fetch(), true), u32(product));
        overflow = product != s32(product);
        carry = false;
        continue;
      }
      if (op == 0xc9) value = first | second; // BISL3
      else if (op == 0xcb) value = second & ~first; // BICL3
      else value = first ^ second;                // XORL3
      break;
    }
    case 0x91: case 0xb1: case 0xd1: { // CMPB, CMPW, CMPL
      const unsigned bytes = op == 0x91 ? 1 : op == 0xb1 ? 2 : 4;
      const u32 mask = ~0u >> (32 - 8 * bytes);
      const u32 first = source(bytes) & mask;
      const u32 second = source(bytes) & mask;
      zero = first == second;
      negative = bytes == 1 ? s8(first) < s8(second) :
                 bytes == 2 ? s16(first) < s16(second) : s32(first) < s32(second);
      carry = first < second;
      overflow = false;
      continue;
    }
    case 0xb8: case 0xb9: { // BISPSW, BICPSW
      const u32 mask = u16(source(2));
      if (mask & ~0xefu) FAILURE(NotImplemented, "Console PSW mask");
      set_psw(op == 0xb8 ? status() | mask : status() & ~mask);
      continue;
    }
    case 0xdc: { // MOVPSL preserves condition codes.
      const u32 flags = status();
      store(location(fetch(), true), flags);
      set_psw(flags);
      continue;
    }
    case 0xda: { // MTPR
      value = source();
      const u32 index = processor_register(true);
      if (index == tbchk) {
        // TBCHK sets V on a translation hit (CPU manual, section 2.5.5).
        overflow = lookup(value).page == (value >> 9);
        continue;
      }
      if (index == lmbox) {
        // LMBOX posts a conditional write to LMBPR (EK-KA7AA-TM, 6.2).
        // The two longwords need not share a cache line. Z reports
        // acceptance, independent of the mailbox completion status.
        const u32 port = translate(deferred(value), true);
        const u32 address = deferred(value + 4);
        zero = port == 0xfa000c00;
        if (!zero) continue;
        if (address & 63) FAILURE_1(NotImplemented, "Unaligned mailbox %08X", address);
        // DMA may evict the mailbox from B-cache during an XMI transfer.
        u32 mailbox[16];
        auto* line = module->console_ram(address) ? cache_word(address, 4, false) : nullptr;
        if (line) std::copy_n(line, 16, mailbox);
        // The IOP and XMI hose are shared. DMA uses the issuing CPU's
        // coherent memory view, regardless of which CPU owns the device.
        if (system.modules.front()->console_mailbox(line ? mailbox : nullptr, dma))
          std::copy_n(mailbox + 8, 4, cache_word(address, 4, true) + 8);
        else if (!line)
          hard_error = true;
        continue;
      }
      write_ipr(index, value);
      // V07 and later consoles enable both P-cache streams at different PCs.
      if (trace_boot && console_start && index == pcctl && (value & 3) == 3) {
        printf("%%SYS-I-CONSOLE: PC=%08X SID=%08X R0=%08X PCCTL=%02X "
               "PCTAG writes=%u console=%u instructions=%u\n",
               pc, ipr[sid], r[0], value, tag_writes, count - console_start, count);
      }
      continue;
    }
    case 0xdb: value = read_ipr(processor_register(false)); break; // MFPR
    case 0xd5: { // TSTL
      value = source();
      if ((ipr[pcctl] & 0x11) == 0x11 && read_address < cache_bytes && !(ipr[pcsts] & 1)) {
        // The parity tests load a quadword, alter PCDAP or one bank's
        // PCTAG, then probe again (EK-KA7AA-TM, Tables 2-41 to 2-45).
        const u32 address = read_address & ~7u;
        const unsigned row = (address >> 5) & 127;
        const unsigned q = (address >> 3) & 3;
        const unsigned valid = 2u << q;
        u32 errors = 0;
        for (unsigned bank = 0; bank < 2; ++bank) {
          const unsigned slot = row + bank * 128;
          auto& tag = pc_tags[slot];
          if (std::bitset<32>(tag & 0xfffff020).count() & 1)
            errors |= bank ? 4 : 8;
          if ((tag ^ address) & 0xfffff000) continue;
          auto& parity = pc_parity[slot * 4 + q];
          u8 expected = 0;
          for (unsigned i = 0; i < 8; ++i)
            expected |= u8((std::bitset<8>(read_byte(address + i)).count() & 1) << i);
          if ((tag & valid) && parity != expected) errors |= 2;
          if (!bank && !(tag & valid)) {
            parity = expected;
            tag |= valid;
          }
        }
        if (errors) {
          ipr[pcsts] |= errors | 0x1c1; // DREAD and LOCK
          ipr[pcadr] = address;
          soft_error = true;
        }
      }
      set_nz(s32(value));
      carry = false;
      continue;
    }
    case 0xd6: case 0xd7: { // INCL, DECL
      const auto dst = location(fetch(), true);
      const bool inc = op == 0xd6;
      const u32 next = load(dst) + (inc ? 1u : ~0u);
      store(dst, next);
      overflow = next == (inc ? 0x80000000 : 0x7fffffff);
      carry = next == (inc ? 0u : ~0u);
      check_integer_overflow();
      continue;
    }
    case 0xd4: value = 0; break; // CLRL
    case 0xd0: // MOVL
      value = source();
      if (map_fault || tag_error(read_address, false)) {
        if (map_fault) {
          ipr[0xa4] |= 0x41; // DREAD terminated with a hard bus error.
          ipr[0xa6] = read_address & ~31u;
          soft_error = true;
          map_fault = false;
        }
        machine_check(start, op, read_address);
        continue;
      }
      // A processor read of the injected line checks each longword
      // separately. The two syndromes are for the two halves of a quadword.
      if (read_address < cache_bytes) {
        const u32 syndrome = module->console_fill(read_address);
        if (syndrome && fill_error(read_address, syndrome | (syndrome << 7))) {
          machine_check(start, op, read_address);
          continue;
        }
      }
      if (cpu_csr(read_address) &&
          module->command_parity()) {
        // Repeated errors while BIU_STAT is locked set BIU_SEO. They
        // still fault the read, but leave the first notification alone.
        if (ipr[0xa4] & 15) ipr[0xa4] |= 0x80;
        else {
          ipr[0xa4] |= 0x51; // DREAD_IO terminated with a hard bus error.
          ipr[0xa6] = read_address & ~31u;
          soft_error = true;
        }
        machine_check(start, op, read_address);
        continue;
      }
      // The LILID address cycle acknowledges the local request even
      // with the module isolated from the IOP. No data is returned.
      if (absent_csr(read_address) ||
          (read_address >= 0xfa000a00 && read_address <= 0xfa000ac0 && module->isolated())) {
        module->latch_nxae(gbus(read_address), false);
        machine_check(start, op, read_address);
        continue;
      }
      break;
    case 0x92: case 0xb2: { // MCOMB, MCOMW
      const unsigned bytes = op == 0x92 ? 1 : 2;
      value = ~source(bytes);
      store(location(fetch(), true, bytes), value, bytes);
      continue;
    }
    case 0xd2: value = ~source(); break; // MCOML
    case 0xe0: case 0xe1: case 0xe2: case 0xe3:
    case 0xe4: case 0xe5: case 0xe6: case 0xe7: { // Bit branches, including BBSSI/BBCCI
      u32 saved[15];
      std::copy_n(r, 15, saved);
      const u32 bit = source();
      const unsigned spec = fetch();
      const bool reg = spec >= 0x50 && spec < 0x5f;
      if (reg && bit >= 32) {
        // A register field cannot extend beyond bit 31. Restart at the
        // opcode after undoing auto-increment/decrement of the position.
        std::copy_n(saved, 15, r);
        pc = start;
        enter_vector(0x18, ipr[ipl]);
        continue;
      }
      const u32 addr = reg ? 0 : effective(spec, 1, op >= 0xe2) + (s32(bit) >> 3);
      // Device bit tests read the enclosing Gbus longword.
      u32 bits;
      if (reg) bits = r[spec & 15];
      else if (op >= 0xe2 || translate(addr, false) < 0xf0000000) bits = read_byte(addr);
      else bits = load(memory_operand(addr & ~3u, 4, false)) >> ((addr & 3) * 8);
      const u32 mask = 1u << (reg ? bit : bit & 7);
      if (op >= 0xe2) {
        const bool set = op == 0xe2 || op == 0xe3 || op == 0xe6;
        const u32 result = set ? bits | mask : bits & ~mask;
        if (reg) r[spec & 15] = result;
        else write_byte(addr, u8(result));
      }
      branch(bool(bits & mask) != bool(op & 1));
      continue;
    }
    default: FAILURE_2(NotImplemented, "SROM opcode %02X at %08X", op, start);
    }
    const unsigned dest = fetch();
    store(location(dest, true), value);
    // FRRC takes a separate entry path. Stop after it installs the stack.
    if (recovery_console && op == 0xd0 && dest == 0x5e) {
      if (trace_boot) {
        printf("%%SYS-I-CONSOLE: FRRC PC=%08X ISP=%08X SP=%08X IPL=%02X "
               "console=%u instructions=%u\n",
               pc, ipr[isp], r[14], ipr[ipl], count - console_start, count);
      }
      throw CGracefulException("Recovery console initialized the stack");
    }
    if (trace_boot && op == 0xd0 && dest >= 0x50 && dest < 0x5f &&
        (read_address == watch_ram || (grom_reads == 1 && grom_byte(read_address)))) {
      const bool flash = read_address != watch_ram;
      printf("%%SYS-I-SROM: PC=%08X %s[%08X]=%02X R%u=%08X next=%08X instructions=%u\n",
             start, flash ? "GROM" : "watch", read_address, value, dest & 15,
             r[dest & 15], pc, count);
    }
  } catch (const MemoryFault& fault) {
    if (!restartable)
      FAILURE_2(NotImplemented, "Fault entering vector VA=%08X PC=%08X", fault.va, pc);
    std::copy_n(saved, 16, r);
    set_psw(saved_flags);
    lookup(fault.va) = {};
    ipr[0xe8] = fault.va;
    if (fault.vector == 0x3c) ipr[0xe9] = fault.pte;
    const u32 type = fault.vector == 0x20 ? 1 : fault.vector == 0x24 ? 2 : 3;
    ipr[0xea] = (type << 14) | fault.flags;
    // Ebox microcode handles M=0. Set M in the current PTE
    // and retry the instruction after invalidating the translation
    // (CPU functional specification, section 5.3.3.4).
    if (fault.vector == 0x3c) {
      *cache_word(fault.pte, 4, true) |= 0x04000000;
      continue;
    }
    try {
      enter_vector(fault.vector, ipr[ipl]);
      push(fault.va);
      push(fault.flags);
    } catch (const MemoryFault& nested) {
      FAILURE_2(NotImplemented, "Fault stacking VA=%08X at %08X", fault.va, nested.va);
    }
  }
  // Publish a store in the last instruction before handing off the bus.
  publish_stores();
}

u64 Ruby::ram_offset(u64 address) const noexcept
{
  if (modules.empty()) return address;
  if (get_cpu_num() <= 1) return modules.front()->ram_offset(address);
  // Source-independent cache probes only need the physical RAM range.
  if (address < linear_ram_size() || address >= U64(0x3f0000000)) return address;
  std::lock_guard<std::recursive_mutex> lock(get_device_bus_mutex());
  return modules.front()->ram_offset(address);
}

CSystem::RamMapping Ruby::map_ram(u64 address, const CSystemComponent* source, RamAccess access)
{
  if (get_cpu_num() <= 1 || !source) return {ram_offset(address)};
  if (address >= U64(0x3f0000000)) return {address};
  auto* cpu = requester(source);
  if (cpu->cache_hit(address))
    return cpu->node_id() ? RamMapping{~U64(0), reinterpret_cast<char*>(cpu->cache.data())}
                          : RamMapping{address};
  std::lock_guard<std::recursive_mutex> lock(get_device_bus_mutex());
  const u64 offset = cpu->ram_offset(address);
  if (offset >= linear_ram_size()) return {offset};
  if (!cpu->isolated() && access != RamAccess::Probe) {
    cpu->snoop_ram(u32(address), access == RamAccess::Write);
  }
  return {offset};
}

u64 Ruby::cpu_stx_c(int cpuid, u64 phys, int size, u64 value, CSystemComponent* source)
{
  // At LMBPR, STQ_C reports whether the IOP accepted the request. No
  // load-locked is required. Synchronous service leaves the queue free.
  phys &= U64(0x3ffffffff);
  if (phys == U64(0x3fa000c00) && size == 64) {
    cpu_clear_lock(cpuid);
    WriteMem(phys, size, value, source);
    return 1;
  }
  const u64 stored = CSystem::cpu_stx_c(cpuid, phys, size, value, source);
  if (stored && get_cpu_num() > 1) map_ram(phys, source, RamAccess::Write);
  return stored;
}

u64 Ruby::read_unmapped(u64 address, int size, CSystemComponent* source)
{
  auto* cpu = requester(source);
  cpu->bus_access(address, false, source);
  if (cpu->node_id() && cpu->private_line(address))
    return dram_read(reinterpret_cast<char*>(cpu->cache.data()), address, size);
  if (address < linear_ram_size())
    return dram_read(ram_data(), address, size);
  return CSystem::read_unmapped(address, size, source);
}

void Ruby::write_unmapped(u64 address, int size, u64 data, CSystemComponent* source)
{
  auto* cpu = requester(source);
  cpu->bus_access(address, true, source);
  if (cpu->node_id() && cpu->private_line(address)) {
    dram_write(reinterpret_cast<char*>(cpu->cache.data()), address, size, data);
    return;
  }
  if (address < linear_ram_size())
    cpu_write_ram(address, size, data);
}

int Ruby::service_device_deadlines(std::chrono::steady_clock::time_point now, int budget)
{
  std::lock_guard<std::recursive_mutex> lock(get_device_bus_mutex());
  for (auto* board : modules) board->service(now);
  // Limit JIT chains because PF latches only one tick.
  return (std::min)(budget, 2048);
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
