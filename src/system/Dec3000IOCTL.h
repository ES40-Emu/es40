/* ES40 emulator -- DEC 3000 IOCTL real-time clock and battery-backed RAM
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

#ifndef ES40_DEC3000_IOCTL_H
#define ES40_DEC3000_IOCTL_H

#include "chipset/DS1287A.h"
#include "chipset/TurboChannel.h"
#include "emu/SystemComponent.h"
#include <atomic>
#include <chrono>

class Dec3000IOCTL : public CSystemComponent
{
public:
  static constexpr u32 rtc_reset_n = 1U << 10; // SSR<10> releases the RTC from reset (EK-D3SYS-PM, §7.3.11).

  ~Dec3000IOCTL() override;
  int service_clock(std::chrono::steady_clock::time_point now, int budget);
  void start_threads() override;
  void stop_threads() override;
  void check_state() override { flush_storage(); }
  void flush_storage() override;
  int RestoreState(FILE* file) override;
  void finalize_restore() noexcept override;

protected:
  Dec3000IOCTL(CConfigurator* cfg, TurboChannel::Slot connection)
    : CSystemComponent(cfg, &connection.system()), tc_slot(connection) {}

  void register_clock(const char* default_path, int dense, int sparse);
  void refresh_devices();
  virtual void advance_peripherals(u64) {}
  void update_clock_irq(bool force = false);
  static u32 enabled_bytes(u32 enables);
  TurboChannel::Slot tc_slot;
  u32 support = 0;
  DS1287A rtc;
  std::chrono::steady_clock::time_point device_sample{};

private:
  s64 clock_deadline_ns() const;
  bool clock_irq_asserted = false;
  std::atomic<s64> deadline_ns{0}; // 0 when disarmed, -1 while IRQ1 is awaiting acknowledgement.
};

#endif
