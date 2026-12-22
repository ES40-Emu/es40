/* ES40 emulator -- KDM70 XMI disk controller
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

#ifndef ES40_KDM70_H
#define ES40_KDM70_H

#include "emu/SystemComponent.h"
#include "DiskController.h"
#include <functional>

class CKDM70 final : public CDiskController, public CSystemComponent
{
public:
  // The bus master must publish stores through the host memory system.
  struct Dma {
    std::function<bool(u32 address, u32& value, bool write)> access;
    bool read(u32 address, u32& value) const { return access(address, value, false); }
    bool write(u32 address, u32 value) const { return access(address, value, true); }
  };

  CKDM70(CConfigurator* cfg, CSystem* system)
    : CDiskController(1, units), CSystemComponent(cfg, system)
  {
    reset();
    save_item(sa, "sa");
    save_item(pd, "pd");
    save_item(comm, "comm");
    save_item(step1, "step1");
    save_item(page_size, "page_size");
    save_item(cmd_index, "cmd_index");
    save_item(rsp_index, "rsp_index");
    save_item(online, "online");
    save_item(protected_unit, "protected_unit");
  }

  bool read(u32 offset, u32& data, const Dma& dma);
  bool write(u32 offset, u32 data, const Dma& dma);
  void reset();
  u32 take_interrupt();

private:
  static constexpr u32 units = 2;
  void command(const Dma& dma, const u32* cmd, u32* rsp);
  bool poll(const Dma& dma);
  u32 sa = 0, pd = 0, comm = 0, step1 = 0, cmd_index = 0, rsp_index = 0;
  u32 page_size;
  bool online[units]{}, protected_unit[units]{}, interrupt = false;
};

#endif
