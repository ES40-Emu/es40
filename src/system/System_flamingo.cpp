/* ES40 emulator -- DEC 3000 Models 500/500S system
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
#include "system/System_flamingo.h"
#include "system/Dec3000MCR.h"
#include "system/Dec3000TC.h"
#include "config/Configurator.h"

static unsigned checked_memory_bits(u64 bits)
{
  if (bits < 25 || bits > 30) // Installed memory ranges from 32 to 1024 MiB (EK-D3SYS-PM, §1.3).
    FAILURE(Configuration, "Flamingo memory.bits must be 25 through 30 (32 to 1024 MiB)");
  return static_cast<unsigned>(bits);
}

Flamingo::Flamingo(CConfigurator* cfg)
  : CSystem(cfg, ~U64(0), checked_memory_bits(cfg->get_num_value("memory.bits", false, 25)))
{
}

void Flamingo::attach_board_devices(CConfigurator* cfg)
{
  dec3000_tc_options<0, 1, 2, 3, 4, 5>(tc);
  mcr = new Dec3000MCR<8>(cfg, this, [this] { refresh_memory_map(); });
  refresh_memory_map();
  new TC0Registers(cfg, this, tc);
}

CSystem::Ev4SromFormat Flamingo::ev4_srom_format(u64 bytes, size_t) const noexcept
{
  // One EPROM holds eight serial programs; D0 selects power-up (EK-D3SYS-PM, §§1.3, 13.1).
  return bytes == 65536 ? Ev4SromFormat::ParallelPromD0 : Ev4SromFormat::Invalid;
}

void Flamingo::ResetMem(unsigned int membits)
{
  CSystem::ResetMem(checked_memory_bits(membits));
  if (mcr)
    mcr->ResetPCI();
}

void Flamingo::refresh_memory_map()
{
  const u64 installed = U64(1) << get_memory_bits();
  // Each SIMM octet has up to two logical banks (EK-FLAMI-SV, Fig. 2–13; EK-D3SYS-PM, §4.1).
  bank_bytes = installed < (U64(128) << 20) ? U64(32) << 20 : U64(128) << 20;
  fitted_banks = unsigned(installed / bank_bytes);
  linear_bytes = 0;
  while (linear_bytes < installed && ram_offset(linear_bytes) == linear_bytes)
    linear_bytes += U64(8) << 20; // PA<23> is the lowest bank compare bit (EK-D3SYS-PM, §4.1.1).
  ram_mapping_changed();
}

u64 Flamingo::ram_offset(u64 address) const noexcept
{
  // PA<30> selects the uncached alias; tag diagnostics and TURBOchannel space are not RAM (EK-D3SYS-PM, Table 5).
  const u64 offset = address & ~U64(0x40000000);
  return mcr && !(offset >> 30) ? mcr->translate(offset, bank_bytes, fitted_banks) : ~U64(0);
}
