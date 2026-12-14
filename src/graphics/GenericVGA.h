/* ES40 emulator.
 * Copyright (C) 2026 ES40 Emulator contributors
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

#ifndef ES40_GENERIC_VGA_H
#define ES40_GENERIC_VGA_H

#include "VGA.h"
#include "base/Thread.h"
#include "gui/gui.h"
#include <atomic>
#include <memory>

// Standard PCI VGA for the open-source VGABIOS project.
class CGenericVGA final : public vga_device, public CRunnable,
                          public CDisplayOutputProvider
{
public:
  CGenericVGA(CConfigurator* cfg, CSystem* system, int bus, int device,
    bx_gui_c& display);
  ~CGenericVGA() override;
  void init() override;
  void ResetPCI() override;
  bool decodes_memory_access(int index, u64 address, int dsize,
    bool write) const noexcept override;
  u32 ReadMem_Legacy(int index, u32 address, int dsize) override;
  void WriteMem_Legacy(int index, u32 address, int dsize, u32 data) override;
  u32 ReadMem_Bar(int func, int bar, u32 address, int dsize) override;
  void WriteMem_Bar(int, int, u32, int, u32) override {} // read-only ROM

  void start_threads() override;
  void stop_threads() override;
  void check_state() override;
  void run() override;
  int SaveState(FILE* f) override;
  int RestoreState(FILE* f) override;

private:
  void recompute_params() override;
  unsigned character_width() const;
  u8 input_status();
  void bios_message(u8 byte);
  void update();

  std::unique_ptr<u8[]> m_vram;
  u8 m_rom[65536]{};
  char m_line[256];
  unsigned m_length = 0;

  CThread m_thread{"vga"};
  std::atomic<bool> m_stop{true}, m_pause{false}, m_pause_ack{false};
};

#endif
