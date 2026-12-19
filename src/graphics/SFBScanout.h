/* ES40 emulator -- DEC SFB and Bt459 scanout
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

#ifndef ES40_SFB_SCANOUT_H
#define ES40_SFB_SCANOUT_H

#include "es40_endian.h"
#include "graphics/Bt459.h"
#include "graphics/SFB.h"
#include "gui/gui.h"
#include <algorithm>
#include <mutex>
#include <vector>

class SFBScanout
{
public:
  SFBScanout(decsfb_device& asic, bt459_device& ramdac) : sfb(asic), dac(ramdac) {}

  bool advance_retrace(u64& frame, u64 retraces = 1)
  {
    const unsigned width = sfb.width(), height = sfb.height();
    set_timing();
    const u8* data = pixels(width, height);
    bool changed = false;
    for (u64 remaining = retraces; remaining; --remaining) {
      dac.sample_signature(width, height, frame, data); // Accumulate active pixels even on unchanged frames (Bt459 pp. 4-157, 4-176).
      // Sample the last completed frame before retrace moves its cursor (Bt459 pp. 4-160, 4-177).
      if (remaining == 1)
        dac.sample_comparator(width, height, frame, decsfb_device::dot_clock, [this](u32 offset) { return sfb.pixel(sfb.video_base() + offset); });
      ++frame;
      if (dac.latch_coordinates() || dac.blink_changed(frame))
        changed = true;
    }
    sfb.vertical_blank(); // Assertion is gated by ENABLE_INTERRUPT (EK-TRBOC-MG, Table 5-7; EK-D3SYS-PM, §6.4.9).
    return changed;
  }

private:
  u8* pixels(unsigned width, unsigned height)
  {
    const u32 base = sfb.video_base();
    const size_t bytes = size_t((width * dac.bits_per_pixel() + 7) / 8) * height;
#ifdef ES40_LITTLE_ENDIAN
    if (base + bytes <= decsfb_device::vram_size)
      return reinterpret_cast<u8*>(sfb.get_vram()) + base;
#endif
    wrapped_pixels.resize(bytes);
    for (size_t offset = 0; offset < bytes; ++offset)
      wrapped_pixels[offset] = sfb.pixel(base + u32(offset));
    return wrapped_pixels.data();
  }

  void set_timing()
  {
    // Horizontal alignment follows DEC OSF/1 sfb_bot; V starts at blanking's second sync pulse (Bt459 pp. 4-160–161).
    const u32 horizontal = sfb.read(0x64 >> 2), vertical = sfb.read(0x68 >> 2);
    const int hsync_to_active = 4 * (((horizontal >> 14) & 127) + ((horizontal >> 21) & 127)) - 3;
    const int blank_lines = ((vertical >> 11) & 31) + ((vertical >> 16) & 63) + ((vertical >> 22) & 63);
    dac.set_scanout(hsync_to_active, (std::max)(0, blank_lines - 1));
  }

public:
  void render(u64 frame)
  {
    const unsigned width = sfb.width(), height = sfb.height();
    active = sfb.video_valid() && width && height;
    if (!active)
      return;
    if (unsigned(bitmap.width()) != width || unsigned(bitmap.height()) != height) {
      bitmap.resize(width, height);
      screen.set_visible_area(width, height);
    }
    set_timing();
    screen.set_frame_number(frame);
    dac.screen_update(screen, bitmap, bitmap.cliprect(), pixels(width, height));
  }

  void update_output(CDisplayOutput& output, bool present)
  {
    std::lock_guard<bx_gui_c> display_lock(output.display());
    output.display().handle_events();
    if (!present)
      return;
    if (active)
      output.present_argb32(bitmap.raw(), bitmap.width(), bitmap.height());
    else
      output.clear_screen();
    output.display().flush();
  }

private:
  decsfb_device& sfb;
  bt459_device& dac;
  screen_device screen;
  bitmap_rgb32 bitmap;
  std::vector<u8> wrapped_pixels;
  bool active = false;
};

#endif
