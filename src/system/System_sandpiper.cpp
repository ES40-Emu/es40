/* ES40 emulator -- DEC 3000 Models 400/400S system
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
#include "CPU/AlphaCPU.h"
#include "system/System_sandpiper.h"
#include "system/Dec3000TC.h"
#include "system/TCDS53C94.h"
#include "system/Dec3000MCR.h"
#include "system/SandpiperIOCTL.h"
#include "config/Configurator.h"

static unsigned checked_memory_bits(u64 bits)
{
  if (bits < 25 || bits > 29) // Installed memory ranges from 32 to 512 MiB (EK-D3SYS-PM, §1.2).
    FAILURE(Configuration, "Sandpiper memory.bits must be 25 through 29 (32 to 512 MiB)");
  return static_cast<unsigned>(bits);
}

Sandpiper::Sandpiper(CConfigurator* cfg)
  : CSystem(cfg, ~U64(0), checked_memory_bits(cfg->get_num_value("memory.bits", false, 25)))
{
}

Sandpiper::~Sandpiper()
{
  if (io_control)
    io_control->stop_threads();
  destroy_components();
}

void Sandpiper::attach_board_devices(CConfigurator* cfg)
{
  dec3000_tc_options<3, 4, 5>(tc);
  mcr = new Dec3000MCR<4>(cfg, this, [this] { refresh_memory_map(); });
  refresh_memory_map();
  io_control = new SandpiperIOCTL(cfg, dec3000_tc_slot<7>(tc));
  new TC0Registers(cfg, this, tc);
  tcds = new TCDS53C94(cfg, dec3000_tc_slot<6>(tc), TCDS53C94::Channels::AB);
}

CDiskController& Sandpiper::scsi_controller()
{
  return *tcds;
}

KeyboardInput* Sandpiper::keyboard_input()
{
  return io_control ? io_control->keyboard_input() : nullptr;
}

MouseInput* Sandpiper::mouse_input()
{
  return io_control ? io_control->mouse_input() : nullptr;
}

QueuedInput* Sandpiper::queued_input()
{
  return io_control;
}

bool Sandpiper::read_diagnostics(u8& code) const
{
  if (!io_control)
    return false;
  code = io_control->diagnostic_code();
  return true;
}

int Sandpiper::service_device_deadlines(std::chrono::steady_clock::time_point now, int budget)
{
  return io_control->service_clock(now, budget);
}

CSystem::Ev4SromFormat Sandpiper::ev4_srom_format(u64 bytes, size_t) const noexcept
{
  return bytes == 65536 ? Ev4SromFormat::ParallelPromD0 : Ev4SromFormat::Invalid;
}

int Sandpiper::LoadROM()
{
  if (!config()->get_bool_value("boot.direct_srm", false))
    return 0;

  dec3000_direct_srm(*this, *mcr, *io_control, bank_bytes, fitted_banks);
  printf("%%SAND-I-DIRECTSRM: Starting SYSROM in PALmode at physical 0x4000.\n");
  return 0;
}

void Sandpiper::ResetMem(unsigned int membits)
{
  CSystem::ResetMem(checked_memory_bits(membits));
  if (mcr)
    mcr->ResetPCI();
}

void Sandpiper::refresh_memory_map()
{
  const u64 installed = U64(1) << get_memory_bits();
  // Fit consecutive 32 or 128 MiB logical banks for the configured total (EK-D3SYS-PM, §§1.2, 4.1).
  bank_bytes = installed < (U64(128) << 20) ? U64(32) << 20 : U64(128) << 20;
  fitted_banks = unsigned(installed / bank_bytes);
  linear_bytes = 0;
  while (linear_bytes < installed && ram_offset(linear_bytes) == linear_bytes)
    linear_bytes += U64(8) << 20; // PA<23> is the lowest bank compare bit (EK-D3SYS-PM, §4.1.1).
  ram_mapping_changed();
}

u64 Sandpiper::ram_offset(u64 address) const noexcept
{
  // PA<30> selects the uncached alias; tag diagnostics and TURBOchannel space are not RAM (EK-D3SYS-PM, Table 5).
  const u64 offset = address & ~U64(0x40000000);
  return mcr && !(offset >> 30) ? mcr->translate(offset, bank_bytes, fitted_banks) : ~U64(0);
}

bool Sandpiper::lock_addresses_match(int, u64 locked, u64 address) const
{
  return dec3000_ram_lock_matches(*this, locked, address);
}

void Sandpiper::pio_write(u64 address, int dsize, u64 data, CSystemComponent* source)
{
  dec3000_break_lock_on_tc_write(*this, address, source);
  CSystem::pio_write(address, dsize, data, source);
}
