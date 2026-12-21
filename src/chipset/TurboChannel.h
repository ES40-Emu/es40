/* ES40 emulator -- TURBOchannel slot wiring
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

#ifndef ES40_TURBOCHANNEL_H
#define ES40_TURBOCHANNEL_H

#include "system/System.h"
#include <chrono>
#include <functional>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

class TurboChannel
{
public:
  using DmaMap = std::function<std::optional<u64>(unsigned, u64, bool)>;

  struct SparseWindow {
    u64 base;
    unsigned stride;
  };

  static u32 enabled_bytes(u32 enables)
  {
    u32 result = 0;
    for (unsigned lane = 0; lane < 4; ++lane)
      if (enables & (1U << lane))
        result |= 0xffU << (lane * 8);
    return result;
  }

  static u32 sparse_write_enables(bool sparse, int dsize, u64 data)
  {
    // Sparse STQ carries byte enables in D<35:32>; 0000 writes all four bytes (EK-D3SYS-PM, App. A.1, Tables 76, 78).
    const u32 enables = sparse && dsize == 64 ? u32(data >> 32) & 0xf : 0;
    return enables ? enables : 0xf;
  }

  static u32 sparse_write_lanes(bool sparse, int dsize, u64 data)
  {
    const u32 enables = sparse_write_enables(sparse, dsize, data);
    return enables == 0xf ? 0xffffffffU : enabled_bytes(enables);
  }

  class Slot
  {
    friend class TurboChannel;
  public:
    CSystem& system() const { return bus.host; }
    u32 sparse_read_lanes() const { return bus.read_lanes; }
    std::optional<u64> dma_address(u64 address, bool write) const
    {
      return bus.dma_map ? bus.dma_map(line, address, write) : std::optional<u64>(address);
    }

    void map_dense(CSystemComponent* device, int index, u64 offset, u64 length) const
    {
      system().RegisterMemory(device, index, dense_base + offset, length);
    }

    void map_sparse(CSystemComponent* device, int index, u64 offset, u64 sparse_length) const
    {
      if (sparse)
        system().RegisterMemory(device, index, sparse->base + sparse->stride * offset, sparse_length);
    }

    void map_pair(CSystemComponent* device, int dense_index, int sparse_index, u64 offset, u64 length) const
    {
      map_dense(device, dense_index, offset, length);
      if (sparse)
        map_sparse(device, sparse_index, offset, sparse->stride * length);
    }

    void connect_irq(std::function<bool()> source) const
    {
      if (bus.sources.size() <= line)
        bus.sources.resize(line + 1);
      if (bus.sources[line])
        FAILURE(Configuration, "TURBOchannel interrupt line already connected");
      bus.sources[line] = std::move(source);
    }
    void irq_changed() const { if (bus.changed) bus.changed(); }
    void connect_reset(CSystemComponent& device) const { bus.reset_targets.push_back(&device); }

  private:
    Slot(TurboChannel& host_bus, unsigned irq_line, u64 dense, std::optional<SparseWindow> sparse_window)
      : bus(host_bus), dense_base(dense), sparse(sparse_window), line(irq_line) {}
    TurboChannel& bus;
    u64 dense_base;
    std::optional<SparseWindow> sparse;
    unsigned line;
  };

  explicit TurboChannel(CSystem& system, std::function<void()> irq_changed = {})
    : host(system), changed(std::move(irq_changed)) {}

  void connect_host(std::function<void()> irq_changed, DmaMap translate, bool (*is_slot_io)(u64))
  {
    changed = std::move(irq_changed);
    dma_map = std::move(translate);
    slot_io = is_slot_io;
  }

  void reset_slots(std::chrono::milliseconds duration)
  {
    set_reset_remaining(duration);
    for (auto* device : reset_targets)
      device->ResetPCI();
  }

  void wait_for_access(u64 address)
  {
    if (reset_until == Clock::time_point{} || !slot_io || !slot_io(address))
      return;
    std::this_thread::sleep_until(reset_until);
    reset_until = {};
  }

  std::chrono::nanoseconds reset_remaining()
  {
    if (reset_until == Clock::time_point{})
      return {};
    const auto now = host.device_access_time();
    if (now < reset_until)
      return std::chrono::duration_cast<std::chrono::nanoseconds>(reset_until - now);
    reset_until = {};
    return {};
  }

  void set_reset_remaining(std::chrono::nanoseconds remaining)
  {
    reset_until = remaining.count() ? host.device_access_time() + remaining : Clock::time_point{};
  }

  void set_sparse_read_lanes(u32 lanes) { read_lanes = lanes; }

  Slot slot(unsigned line, u64 dense_base, std::optional<SparseWindow> sparse = std::nullopt)
  {
    if (line >= 32)
      FAILURE(Configuration, "TURBOchannel line exceeds the interrupt bitmap");
    return Slot(*this, line, dense_base, sparse);
  }

  void add_option_slot(Slot connector)
  {
    if (&connector.bus != this)
      FAILURE(Configuration, "TURBOchannel slot belongs to another bus");
    if (options.empty())
      host.register_turbochannel(*this);
    options.push_back(connector);
  }

  Slot option_slot(unsigned number) const
  {
    if (number >= options.size())
      FAILURE_1(Configuration, "No TURBOchannel option slot tc%u on this system", number);
    return options[number];
  }

  unsigned interrupt_lines() const
  {
    unsigned levels = 0;
    for (unsigned line = 0; line < sources.size(); ++line)
      if (sources[line] && sources[line]())
        levels |= 1U << line;
    return levels;
  }

private:
  using Clock = std::chrono::steady_clock;
  CSystem& host;
  u32 read_lanes = 0xffffffffU;
  std::function<void()> changed;
  DmaMap dma_map;
  bool (*slot_io)(u64) = nullptr;
  Clock::time_point reset_until{};
  std::vector<CSystemComponent*> reset_targets;
  std::vector<Slot> options;
  std::vector<std::function<bool()>> sources;
};

#endif
