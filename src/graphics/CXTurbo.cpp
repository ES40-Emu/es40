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
#include "es40_endian.h"

enum CXTurboRange { Asic, Ramdac, Display, Alternate, Offscreen, DisplayAlias, OffscreenAlias, GP0, GP1, RangeMask = 0xf, AtSlotBase = 0x10 };

CXTurbo::CXTurbo(CConfigurator* cfg, TurboChannel::Slot connection, Mapping mapping)
  : CSystemComponent(cfg, &connection.system()), CDisplayOutputProvider(0), slot(connection),
    sfb(machine_config{}, "sfb", nullptr, 25000000), dac(machine_config{}, "ramdac", nullptr, 0)
{
  // Onboard CXTurbo responds only in dense space, in slot 6 on Pelican (EK-D3SYS-PM, Tables 6–7 and §6.1).
  auto map_window = [this](u64 base, int alias) {
    slot.map_dense(this, Asic | alias, base + 0x100000, 0x20000);
    slot.map_dense(this, GP0 | alias, base + 0x140000, 0x40000);
    slot.map_dense(this, GP1 | alias, base + 0x180000, 0x40000);
    slot.map_dense(this, Ramdac | alias, base + 0x1c0000, 0x40000);
    for (int index = Display; index <= OffscreenAlias; ++index) {
      if (alias && (index == Offscreen || index == OffscreenAlias))
        continue;
      slot.map_dense(this, index | alias, base + (index - Display + 1) * decsfb_device::vram_size, decsfb_device::vram_size);
    }
    // OSF/1 sfb_map_unmap_screen cycles eight dense display aliases at 4 MiB intervals.
    if (alias)
      for (int cycle = 1; cycle < 8; ++cycle)
        slot.map_dense(this, Display | alias | (cycle << 5), base + (2 * cycle + 1) * decsfb_device::vram_size, decsfb_device::vram_size);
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
  index &= RangeMask;
  if (!write && (index == GP0 || index == GP1))
    return false;
  return (dsize == 32 || dsize == 64) && (offset & (dsize / 8 - 1)) == 0;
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

void CXTurbo::write_word(int index, u32 offset, u32 value)
{
  index &= RangeMask;
  if (index == GP0 || index == GP1) {
    gp_outputs[index - GP0] = value & 1; // GP0 and GP1 each latch one output bit (EK-D3SYS-PM, Table 14).
    return;
  }
  if (index == Asic) {
    advance_retrace();
    const u64 previous = sfb.frame_period_ns();
    sfb.write(offset >> 2, value);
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
    sfb.vram_w((offset + (index - Display + 1) * decsfb_device::vram_size) >> 2, value);
  } else {
    return;
  }
  dirty = true;
}

u64 CXTurbo::ReadMem(int index, u64 address, int dsize)
{
  std::lock_guard<std::mutex> lock(video_mutex);
  const bool previous_irq = interrupt();
  u64 value = read_word(index, static_cast<u32>(address));
  if (dsize == 64)
    value |= u64(read_word(index, static_cast<u32>(address) + 4)) << 32;
  if (previous_irq != interrupt())
    slot.irq_changed();
  return value;
}

void CXTurbo::WriteMem(int index, u64 address, int dsize, u64 value)
{
  std::lock_guard<std::mutex> lock(video_mutex);
  const bool previous_irq = interrupt();
  write_word(index, static_cast<u32>(address), static_cast<u32>(value));
  if (dsize == 64)
    write_word(index, static_cast<u32>(address) + 4, static_cast<u32>(value >> 32));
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

u8* CXTurbo::scanout_data(unsigned width, unsigned height)
{
  const u32 base = sfb.video_base();
  const size_t bytes = size_t((width * dac.bits_per_pixel() + 7) / 8) * height;
#ifdef ES40_LITTLE_ENDIAN
  if (base + bytes <= decsfb_device::vram_size)
    return reinterpret_cast<u8*>(sfb.get_vram()) + base;
#endif
  wrapped_pixels.resize(bytes);
  for (size_t i = 0; i < bytes; ++i)
    wrapped_pixels[i] = sfb.pixel((base + u32(i)) & (decsfb_device::vram_size - 1));
  return wrapped_pixels.data();
}

void CXTurbo::scanout(bitmap_rgb32& bitmap, unsigned width, unsigned height)
{
  if (unsigned(bitmap.width()) != width || unsigned(bitmap.height()) != height) {
    bitmap.resize(width, height);
    screen.set_visible_area(width, height);
  }
  screen.set_frame_number(frame);
  dac.screen_update(screen, bitmap, bitmap.cliprect(), scanout_data(width, height));
}

void CXTurbo::set_scanout_timing()
{
  // Horizontal alignment follows DEC OSF/1 sfb_bot; V starts at blanking's second sync pulse (Bt459 pp. 4-160–161).
  const u32 h = sfb.read(0x64 >> 2), v = sfb.read(0x68 >> 2);
  const int hsync_to_active = 4 * (((h >> 14) & 127) + ((h >> 21) & 127)) - 3;
  const int blank_lines = ((v >> 11) & 31) + ((v >> 16) & 63) + ((v >> 22) & 63);
  dac.set_scanout(hsync_to_active, (std::max)(0, blank_lines - 1));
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
  const unsigned width = sfb.width(), height = sfb.height();
  set_scanout_timing();
  const u8* pixels = scanout_data(width, height);
  for (u64 remaining = retraces; remaining; --remaining) {
    dac.sample_signature(width, height, frame, pixels);
    // Sample the last completed frame before retrace moves its cursor (Bt459 pp. 4-160, 4-177).
    if (remaining == 1)
      dac.sample_comparator(width, height, frame, decsfb_device::dot_clock, [this](u32 offset) { return sfb.pixel(sfb.video_base() + offset); });
    ++frame;
    if (dac.latch_coordinates() || dac.blink_changed(frame))
      dirty = true;
  }
  sfb.vertical_blank();
}

void CXTurbo::run()
{
  try {
    if (m_output.bound())
      m_output.initialize(X_TILESIZE, Y_TILESIZE);
    bitmap_rgb32 bitmap;
    std::unique_lock<std::mutex> lock(video_mutex);
    while (resume != Clock::time_point{}) {
      const bool previous_irq = interrupt();
      advance_retrace();
      // Keep host input responsive when video is blank or its programmed frame is long.
      const u64 now = clock_ns();
      const u64 delay = next_retrace_ns ? std::clamp<u64>(std::max(now, next_retrace_ns) - now, 1000000, 16000000) : 16000000;
      const auto next = Clock::now() + std::chrono::nanoseconds(delay);
      const unsigned width = sfb.width(), height = sfb.height();
      const bool active = sfb.video_valid() && width && height;
      const bool present = m_output.bound() && dirty;
      if (active && present) {
        set_scanout_timing();
        scanout(bitmap, width, height);
      }
      dirty = false;
      const bool irq_changed = previous_irq != interrupt();
      lock.unlock();
      if (irq_changed) {
        // Release the video lock before taking the bus; guest MMIO takes them in the opposite order.
        std::lock_guard<std::recursive_mutex> bus_lock(cSystem->get_device_bus_mutex());
        slot.irq_changed();
      }
      if (m_output.bound()) {
        std::lock_guard<bx_gui_c> display_lock(m_output.display());
        m_output.display().handle_events();
        if (present) {
          if (active)
            m_output.present_argb32(bitmap.raw(), width, height);
          else
            m_output.clear_screen();
          m_output.display().flush();
        }
      }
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
