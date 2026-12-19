/* ES40 emulator -- DEC 3000 TURBOchannel Dual SCSI ASIC registers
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

#ifndef ES40_DEC3000TCDS_H
#define ES40_DEC3000TCDS_H

#include "emu/SystemComponent.h"
#include "chipset/TurboChannel.h"

class Dec3000TCDS : public CSystemComponent
{
public:
  Dec3000TCDS(CConfigurator* cfg, TurboChannel::Slot connection);
  bool interrupt() const;
  bool decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept override;
  u64 ReadMem(int index, u64 address, int dsize) override;
  void WriteMem(int index, u64 address, int dsize, u64 data) override;
  void ResetPCI() override;

protected:
  enum { Dense, Sparse };
  static constexpr u32 dma_reset_n = 1U << 10;
  struct Channel {
    u32 address = 0;
    u32 control = 0;
    u32 first = 0;
    u32 last = 0;
    u32 buffer[32]{};
    bool active = false;
  };

  TurboChannel::Slot slot;
  u32 cir = 0;
  u32 imer = 0;
  Channel channel[2]{};

private:
  u32 read_word(u32 offset) const;
  void write_word(u32 offset, u32 value, u32 mask);
};

#endif
