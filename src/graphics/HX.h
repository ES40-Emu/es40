/* ES40 emulator -- DEC HX TURBOchannel graphics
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

#ifndef ES40_HX_H
#define ES40_HX_H

#include "base/Thread.h"
#include "chipset/TurboChannel.h"
#include "emu/SystemComponent.h"
#include "graphics/GraphicsAccess.h"
#include "graphics/SFBScanout.h"
#include <array>
#include <atomic>
#include <mutex>

class HX final : public CSystemComponent, public CDisplayOutputProvider, public CRunnable
{
public:
  HX(CConfigurator* cfg, TurboChannel::Slot connection, bx_gui_c& display);
  ~HX() override;
  void init() override;
  void start_threads() override;
  void stop_threads() override;
  void ResetPCI() override;
  int RestoreState(FILE* file) override;
  void check_state() override;
  std::string snapshot_identity() const override;
  bool decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept override;
  u64 ReadMem(int index, u64 address, int dsize) override;
  void WriteMem(int index, u64 address, int dsize, u64 data) override;

private:
  enum Range { Dense, Sparse };
  static constexpr u32 asic_base = 0x100000, asic_size = 0x20000; // SFB registers (EK-D3SYS-PM, Table 14).
  static constexpr u32 ramdac_base = 0x1c0000, ramdac_size = 0x40000; // Bt459 window (EK-D3SYS-PM, Table 14).
  static constexpr u32 framebuffer_base = 0x200000; // PMAGB-BA slot offset, before the SFB video base (DEC OSF/1 pmagbba.h).
  u32 read_word(u32 offset);
  void write_word(u32 offset, u32 value, u32 mask);
  void run() override;
  TurboChannel::Slot slot;
  std::atomic<bool> irq_asserted{false};
  decsfb_device sfb;
  bt459_device dac;
  address_map dac_map{4};
  SFBScanout scanout{sfb, dac};
  u64 frame = 0;
  bool dirty = true;
  std::mutex video_mutex;
  CThread worker{"hx"};
  std::atomic<bool> stop{true};
  std::array<u8, 128 * 1024> rom;
  GraphicsAccessSet m_unimplemented_seen;
  unsigned m_unimplemented_printed = 0;
};

#endif
