/* ES40 emulator -- DEC 7000/10000 AXP (Ruby) system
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
#include "system/System_ruby.h"
#include "config/Configurator.h"

[[maybe_unused]] static constexpr char kReservedEV7ZName[] = "EV6v";

static unsigned checked_memory_bits(u64 bits)
{
  // Power-of-two sizes within 64 MiB to 3.5 GiB (EK-71XEA-OV, Table 1-1).
  if (bits < 26 || bits > 31)
    FAILURE(Configuration,
            "Ruby memory.bits must be 26 through 31 (64 MiB to 2 GiB)");
  return static_cast<unsigned>(bits);
}

Ruby::Ruby(CConfigurator* cfg)
  : CSystem(cfg, U64(0x3ffffffff),
            checked_memory_bits(cfg->get_num_value("memory.bits", false, 26)))
{
}

CSystem::Ev4SromFormat Ruby::ev4_srom_format(u64 bytes,
                                            size_t stream_bytes) const noexcept
{
  // The serial stream in the Ruby console image is packed MSB first.
  return bytes == stream_bytes ? Ev4SromFormat::MsbFirstDump
                               : Ev4SromFormat::Invalid;
}

void Ruby::ResetMem(unsigned int membits)
{
  CSystem::ResetMem(checked_memory_bits(membits));
}
