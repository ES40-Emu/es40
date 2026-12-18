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

#include "StdAfx.h"
#include "CPU/AlphaCPU.h"
#include "system/Dec3000IOCTL.h"
#include <algorithm>

Dec3000IOCTL::~Dec3000IOCTL()
{
  try {
    flush_storage();
  } catch (const CException& error) {
    printf("%%RTC-F-NOSAVE: %s\n", error.displayText().c_str());
  }
}

void Dec3000IOCTL::register_clock(const char* default_path, int dense, int sparse)
{
  // One byte per longword, including 50 bytes of NVR (EK-D3SYS-PM, §7.7, §9.5.2.7).
  tc_slot.map_pair(this, dense, sparse, 0x200000, sizeof(rtc.state.regs) * 4);
  rtc.load_battery(myCfg->get_text_value("rom.toy", default_path));
  rtc.set_reset(true);
  save_item(rtc.state.regs, "rtc.regs");
  save_item(rtc.state.visible, "rtc.visible");
  save_item(rtc.state.phase_ns, "rtc.phase_ns");
  save_item(rtc.state.fall_back, "rtc.fall_back");
  save_item(rtc.state.reset_held, "rtc.reset_held");
}

u32 Dec3000IOCTL::enabled_bytes(u32 enables)
{
  u32 result = 0;
  for (unsigned lane = 0; lane < 4; ++lane)
    if (enables & (1U << lane))
      result |= 0xffU << (lane * 8);
  return result;
}

void Dec3000IOCTL::start_threads()
{
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  device_sample = cSystem->device_access_time();
  update_clock_irq();
}

void Dec3000IOCTL::stop_threads()
{
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  refresh_devices();
  device_sample = {};
  update_clock_irq();
}

void Dec3000IOCTL::refresh_devices()
{
  if (device_sample == std::chrono::steady_clock::time_point{})
    return;
  const auto now = cSystem->device_access_time();
  u64 elapsed = 0;
  if (now > device_sample) {
    elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - device_sample).count();
    rtc.advance(elapsed);
    device_sample = now;
  }
  advance_peripherals(elapsed);
}

s64 Dec3000IOCTL::clock_deadline_ns() const
{
  if (device_sample == std::chrono::steady_clock::time_point{})
    return 0;
  if (rtc.interrupt())
    return -1;
  const u64 remaining = rtc.next_irq_ns();
  return remaining ? std::chrono::duration_cast<std::chrono::nanoseconds>(device_sample.time_since_epoch()).count() + s64(remaining) : 0;
}

void Dec3000IOCTL::update_clock_irq(bool force)
{
  deadline_ns.store(clock_deadline_ns(), std::memory_order_relaxed);
  const bool level = rtc.interrupt();
  if (cSystem->get_cpu_num() && (force || level != clock_irq_asserted)) {
    clock_irq_asserted = level;
    cSystem->get_cpu(0)->irq_h(1, level, 0); // The TOY drives IRQ1 directly (EK-D3SYS-PM, §17.5).
  }
}

int Dec3000IOCTL::service_clock(std::chrono::steady_clock::time_point now, int budget)
{
  const s64 due = deadline_ns.load(std::memory_order_relaxed);
  if (!due)
    return budget;
  if (due > 0) {
    const auto remaining = std::chrono::nanoseconds(due) - now.time_since_epoch();
    if (remaining >= std::chrono::milliseconds(1))
      return budget;
    if (remaining <= std::chrono::nanoseconds::zero()) {
      std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
      refresh_devices();
      update_clock_irq();
    }
  }
  // Keep dispatches short near an RTC edge and across the register C acknowledgement (EK-D3SYS-PM, §17.5).
  return (std::min)(budget, 64);
}

void Dec3000IOCTL::flush_storage()
{
  DS1287A::BatteryImage image;
  {
    std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
    refresh_devices();
    if (!rtc.take_battery_image(image))
      return;
  }
  try {
    rtc.save_battery(image);
  } catch (...) {
    std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
    rtc.mark_battery_dirty();
    throw;
  }
}

int Dec3000IOCTL::RestoreState(FILE* file)
{
  if (CSystemComponent::RestoreState(file))
    return -1;
  return rtc.valid_state() && rtc.state.reset_held == !(support & rtc_reset_n) ? 0 : -1;
}

void Dec3000IOCTL::finalize_restore() noexcept
{
  rtc.mark_battery_dirty();
  update_clock_irq(true);
}
