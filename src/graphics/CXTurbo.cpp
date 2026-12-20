/* ES40 emulator -- DEC 3000 CXTurbo graphics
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
#include "graphics/CXTurbo.h"

enum CXTurboRange { Asic, Ramdac, Display, Alternate, Offscreen, DisplayAlias, OffscreenAlias, GP0, GP1, RangeMask = 0xf, AtSlotBase = 0x10, Sparse = 0x100 };

CXTurbo::CXTurbo(CConfigurator* cfg, TurboChannel::Slot connection, Mapping mapping)
  : CSystemComponent(cfg, &connection.system()), CDisplayOutputProvider(0), slot(connection),
    sfb(machine_config{}, "sfb", nullptr, 25000000), dac(machine_config{}, "ramdac", nullptr, 0)
{
  // Onboard CXTurbo is dense-only in Pelican slot 6; Flamingo slot 7 also supports sparse access (EK-D3SYS-PM, Tables 6–7 and §6.1).
  auto map_range = [this, mapping](int index, u64 offset, u64 length) {
    if (mapping == Mapping::WithSparseSpace)
      slot.map_pair(this, index, index | Sparse, offset, length);
    else
      slot.map_dense(this, index, offset, length);
  };
  auto map_window = [&map_range](u64 base, int alias) {
    map_range(Asic | alias, base + 0x100000, 0x20000);
    map_range(GP0 | alias, base + 0x140000, 0x40000);
    map_range(GP1 | alias, base + 0x180000, 0x40000);
    map_range(Ramdac | alias, base + 0x1c0000, 0x40000);
    for (int index = Display; index <= OffscreenAlias; ++index) {
      if (alias && (index == Offscreen || index == OffscreenAlias))
        continue;
      map_range(index | alias, base + (index - Display + 1) * decsfb_device::vram_size, decsfb_device::vram_size);
    }
    // OSF/1 sfb_map_unmap_screen cycles eight dense display aliases at 4 MiB intervals.
    if (alias)
      for (int cycle = 1; cycle < 8; ++cycle)
        map_range(Display | alias | (cycle << 5), base + (2 * cycle + 1) * decsfb_device::vram_size, decsfb_device::vram_size);
  };
  map_window(0x2000000, 0); // SRM uses the window in EK-D3SYS-PM, Table 14.
  if (mapping == Mapping::WithSlotBaseAlias)
    map_window(0, AtSlotBase); // DEC OSF/1 addresses the same SFB at KN16AA_CFB_ADDR on Pelican.
  sfb.set_save_owner(*this);
  dac.set_save_owner(*this);
  sfb.set_time_source([this] { return clock_ns(); });
  sfb.int_cb().set([this](int level) { irq_asserted.store(level != 0); });
  dac.map(dac_map);
  save_item(elapsed_ns, "elapsed_ns");
  save_item(frame, "frame");
  save_item(gp_outputs, "gp_outputs");
  save_item(next_retrace_ns, "next_retrace_ns");
  slot.connect_irq([this] { return interrupt(); });
  slot.connect_reset(*this); // TC0 reset includes CXTurbo (EK-D3SYS-PM, §3.3.9).
}

CXTurbo::~CXTurbo()
{
  if (worker.joinable())
    stop_threads();
}

void CXTurbo::init()
{
  sfb.start();
  dac.start();
  ResetPCI();
}

void CXTurbo::bind_display()
{
  if (bx_gui && !m_output.bound())
    m_output.bind(bx_gui->display_for_output(get_device_path(), 0), myCfg);
}

bool CXTurbo::decodes_memory_access(int index, u64 offset, int dsize, bool write) const noexcept
{
  const int range = index & RangeMask;
  if (!write && (range == GP0 || range == GP1))
    return false;
  return (dsize == 32 || dsize == 64) && !(offset & ((index & Sparse) || dsize == 64 ? 7 : 3));
}

u64 CXTurbo::clock_ns() const
{
  if (resume == Clock::time_point{})
    return elapsed_ns;
  const auto now = cSystem->device_access_time();
  return elapsed_ns + (now > resume ? std::chrono::duration_cast<std::chrono::nanoseconds>(now - resume).count() : 0);
}

u32 CXTurbo::read_word(int index, u32 offset)
{
  index &= RangeMask;
  if (index == Asic)
    return sfb.read(offset >> 2);
  if (index == Ramdac) {
    advance_retrace();
    return dac_map.read_byte((offset >> 2) & 3); // Only D<7:0> connects to the Bt459 (EK-D3SYS-PM, §6.5).
  }
  if (index == Offscreen || index == OffscreenAlias)
    return 0xffffffff; // The second VRAM bank is unpopulated (DEC WRL 93/1, §5.3).
  return sfb.vram_r(offset >> 2);
}

void CXTurbo::write_word(int index, u32 offset, u32 value, u32 mask)
{
  index &= RangeMask;
  if (!mask || (!(mask & 0xff) && (index == GP0 || index == GP1 || index == Ramdac)))
    return;
  if (index == GP0 || index == GP1) {
    gp_outputs[index - GP0] = value & 1; // GP0 and GP1 each latch one output bit (EK-D3SYS-PM, Table 14).
    return;
  }
  if (index == Asic) {
    advance_retrace();
    const u64 previous = sfb.frame_period_ns();
    sfb.write(offset >> 2, value, mask);
    const u64 period = sfb.frame_period_ns();
    if (previous != period) {
      next_retrace_ns = period ? clock_ns() + period : 0;
      wake.notify_one();
    }
  } else if (index == Ramdac) {
    advance_retrace();
    dac.set_frame_number(frame);
    dac_map.write_byte((offset >> 2) & 3, static_cast<u8>(value));
  } else if (index != Offscreen && index != OffscreenAlias) {
    sfb.vram_w((offset + (index - Display + 1) * decsfb_device::vram_size) >> 2, value, mask);
  } else {
    return;
  }
  dirty = true;
}

u64 CXTurbo::ReadMem(int index, u64 address, int dsize)
{
  std::lock_guard<std::mutex> lock(video_mutex);
  const bool previous_irq = interrupt();
  const bool sparse = (index & Sparse) != 0;
  const u32 offset = u32(sparse ? address >> 1 : address);
  const u32 lanes = sparse ? slot.sparse_read_lanes() : 0xffffffffU;
  if (!(lanes & 0xff) && (index & RangeMask) == Ramdac)
    return 0; // A masked byte 0 must not advance the Bt459 port (EK-D3SYS-PM, §§6.5, 9.4.5.2).
  const u32 low = read_word(index, offset) & lanes;
  u64 value = low;
  if (dsize == 64)
    value |= u64(sparse ? low : read_word(index, offset + 4)) << 32; // Sparse LDQ samples once (EK-D3SYS-PM, Tables 75–76).
  if (previous_irq != interrupt())
    slot.irq_changed();
  return value;
}

void CXTurbo::WriteMem(int index, u64 address, int dsize, u64 value)
{
  std::lock_guard<std::mutex> lock(video_mutex);
  const bool previous_irq = interrupt();
  const bool sparse = (index & Sparse) != 0;
  const u32 offset = u32(sparse ? address >> 1 : address);
  // Sparse STQ selects low-longword bytes with bits 35:32 (EK-D3SYS-PM, Table 76).
  const u32 mask = sparse && dsize == 64 ? TurboChannel::enabled_bytes(u32(value >> 32)) : 0xffffffffU;
  write_word(index, offset, u32(value), mask);
  if (!sparse && dsize == 64)
    write_word(index, offset + 4, u32(value >> 32), mask);
  if (previous_irq != interrupt())
    slot.irq_changed();
}

void CXTurbo::ResetPCI()
{
  std::lock_guard<std::mutex> lock(video_mutex);
  sfb.reset();
  frame = 0;
  dac.set_frame_number(frame);
  dac.reset();
  gp_outputs[0] = gp_outputs[1] = 0;
  next_retrace_ns = 0;
  dirty = true;
  slot.irq_changed();
}

int CXTurbo::RestoreState(FILE* file)
{
  if (CSystemComponent::RestoreState(file) || !dac.valid_state())
    return -1;
  dirty = true;
  irq_asserted.store(sfb.interrupt());
  return 0;
}

void CXTurbo::sync_retrace()
{
  std::lock_guard<std::mutex> lock(video_mutex);
  const bool previous_irq = interrupt();
  advance_retrace();
  if (previous_irq != interrupt())
    slot.irq_changed();
}

void CXTurbo::advance_retrace()
{
  if (!next_retrace_ns || resume == Clock::time_point{})
    return;
  const u64 now = clock_ns();
  if (now < next_retrace_ns)
    return;
  const u64 period = sfb.frame_period_ns();
  if (!period)
    return;
  const u64 retraces = 1 + (now - next_retrace_ns) / period;
  next_retrace_ns += retraces * period;
  if (scanout.advance_retrace(frame, retraces))
    dirty = true;
}

void CXTurbo::run()
{
  try {
    if (m_output.bound())
      m_output.initialize(X_TILESIZE, Y_TILESIZE);
    std::unique_lock<std::mutex> lock(video_mutex);
    while (resume != Clock::time_point{}) {
      const bool previous_irq = interrupt();
      advance_retrace();
      // Keep host input responsive when video is blank or its programmed frame is long.
      const u64 now = clock_ns();
      const u64 delay = next_retrace_ns ? std::clamp<u64>(std::max(now, next_retrace_ns) - now, 1000000, 16000000) : 16000000;
      const auto next = Clock::now() + std::chrono::nanoseconds(delay);
      const bool present = m_output.bound() && dirty;
      if (present)
        scanout.render(frame);
      dirty = false;
      const bool irq_changed = previous_irq != interrupt();
      lock.unlock();
      if (irq_changed) {
        // Release the video lock before taking the bus; guest MMIO takes them in the opposite order.
        std::lock_guard<std::recursive_mutex> bus_lock(cSystem->get_device_bus_mutex());
        slot.irq_changed();
      }
      if (m_output.bound())
        scanout.update_output(m_output, present);
      lock.lock();
      if (resume != Clock::time_point{})
        wake.wait_until(lock, next);
    }
  } catch (...) {
    std::lock_guard<std::mutex> lock(video_mutex);
    failure = std::current_exception();
  }
}

void CXTurbo::start_threads()
{
  std::lock_guard<std::mutex> lock(video_mutex);
  if (!worker.joinable()) {
    resume = Clock::now();
    dirty = true;
    worker = std::thread(&CXTurbo::run, this);
  }
}

void CXTurbo::stop_threads()
{
  {
    std::lock_guard<std::mutex> lock(video_mutex);
    if (resume != Clock::time_point{}) {
      elapsed_ns = clock_ns();
      resume = {};
      wake.notify_all();
    }
  }
  if (worker.joinable())
    worker.join();
}

void CXTurbo::check_state()
{
  std::lock_guard<std::mutex> lock(video_mutex);
  if (failure)
    std::rethrow_exception(failure);
}
