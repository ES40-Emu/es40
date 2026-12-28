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

#ifndef ES40_SYSTEM_RUBY_H
#define ES40_SYSTEM_RUBY_H

#include "System.h"
#include "config/Configurator.h"
#include <array>
#include <vector>

class Ruby final : public CSystem
{
public:
  explicit Ruby(CConfigurator* cfg);
  static constexpr int module_slots = config_board_limits(c_ruby).max_cpus;
  // Caller holds the device bus mutex. Return the populated LSB slot mask.
  u8 read_module_leds(std::array<u8, module_slots>& values) const;
  // Sample and request the primary console halt under the device bus mutex.
  enum class HaltState { Unsupported, Masked, Asserted, Ready };
  HaltState halt_state() const;
  bool request_halt();
  bool cpu_starts_at_reset(int) const noexcept override { return true; }
  void attach_board_devices(CConfigurator* cfg) override;
  int service_device_deadlines(std::chrono::steady_clock::time_point now, int budget) override;
  u64 default_cpu_hz() const noexcept override { return 182000000; }
  Ev4SromFormat ev4_srom_format(u64 bytes,
                               size_t stream_bytes) const noexcept override;
  void ResetMem(unsigned int membits) override;
  u64 ram_offset(u64 address) const noexcept override;
  u64 direct_ram_size() const noexcept override { return get_cpu_num() > 1 ? 0 : linear_ram_size(); }
  RamMapping map_ram(u64 address, const CSystemComponent* source, RamAccess access) override;
  u64 cpu_stx_c(int cpuid, u64 phys, int size, u64 value, CSystemComponent* source) override;
  bool lock_addresses_match(int, u64 locked, u64 address) const override
  {
    // LLOCK compares PA<33:6> for memory-space accesses (EK-KN7AA-TM, p. 9-26).
    return address < linear_ram_size() && (locked ^ address) < 64;
  }
  bool bypasses_cpu_cache(u64 address) const noexcept override
  {
    // KN7AA I/O space has PA<33:28> all set (EK-KN7AA-TM, section 2.2).
    return (address >> 28) == 0x3f;
  }
private:
  void bind_board_devices() override;
  void run_board_cpu() override;
  bool supports_snapshots() const noexcept override { return get_cpu_num() != 0; }
  void select_bus_master(CSystemComponent* source) override;
  struct Processor;
  void run_srom(const u8 (&pcache)[8192]);
  u64 read_unmapped(u64 address, int size, CSystemComponent* source) override;
  void write_unmapped(u64 address, int size, u64 data, CSystemComponent* source) override;
  class KN7AA;
  KN7AA* requester(const CSystemComponent* source) const noexcept;
  std::vector<KN7AA*> modules;
};

#endif
