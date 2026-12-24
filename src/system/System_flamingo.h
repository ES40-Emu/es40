/* ES40 emulator -- DEC 3000 Models 500/500S system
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

#ifndef ES40_SYSTEM_FLAMINGO_H
#define ES40_SYSTEM_FLAMINGO_H

#include "System.h"
#include "chipset/TurboChannel.h"

template<unsigned Banks> class Dec3000MCR;
class CXTurbo;
class FlamingoIOCTL;
class TCDS53C94;
class CDiskController;

// The 500 workstation and 500S server use the same CPU subsystem (EK-FLMNG-TM, §1).
class Flamingo final : public CSystem
{
public:
  explicit Flamingo(CConfigurator* cfg);
  ~Flamingo() override;
  KeyboardInput* keyboard_input() override;
  MouseInput* mouse_input() override;
  QueuedInput* queued_input() override;
  // Caller holds the device bus mutex.
  bool read_diagnostics(u8& code) const;
  void attach_board_devices(CConfigurator* cfg) override;
  CDiskController& scsi_controller();
  void bind_board_devices() override;
  int service_device_deadlines(std::chrono::steady_clock::time_point now, int budget) override;
  u64 default_cpu_hz() const noexcept override { return 150000000; } // EK-FLMNG-TM, Table 1–1.
  Ev4SromFormat ev4_srom_format(u64 bytes, size_t) const noexcept override;
  int LoadROM() override;
  void ResetMem(unsigned int membits) override;
  u64 ram_offset(u64 address) const noexcept override;
  u64 linear_ram_size() const noexcept override { return linear_bytes; }
  bool bypasses_cpu_cache(u64 address) const noexcept override { return (address >> 30) == 1; }

private:
  void refresh_memory_map();
  bool lock_addresses_match(int cpuid, u64 locked, u64 address) const override;
  void pio_write(u64 address, int dsize, u64 data, CSystemComponent* source) override;
  TurboChannel tc{*this};
  Dec3000MCR<8>* mcr = nullptr;
  FlamingoIOCTL* io_control = nullptr;
  TCDS53C94* tcds = nullptr;
  CXTurbo* graphics = nullptr;
  u64 bank_bytes = 0, linear_bytes = 0;
  unsigned fitted_banks = 0;
};

#endif
