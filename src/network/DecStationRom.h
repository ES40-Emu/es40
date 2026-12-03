/* ES40 emulator -- DEC Ethernet station address ROM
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

#ifndef ES40_DEC_STATION_ROM_H
#define ES40_DEC_STATION_ROM_H

#include "datatypes.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>

using DecStationRom = std::array<u8, 32>;

inline bool build_dec_station_rom(DecStationRom& prom, std::array<u8, 6> station, const char* mac)
{
  if (mac) {
    if (std::strlen(mac) != 17 || !std::strchr(":-.", mac[2]))
      return false;
    for (unsigned i = 0; i < station.size(); ++i) {
      const char* pair = mac + 3 * i;
      unsigned value;
      auto parsed = std::from_chars(pair, pair + 2, value, 16);
      if (parsed.ec != std::errc() || parsed.ptr != pair + 2 || (i < 5 && pair[2] != mac[2]))
        return false;
      station[i] = u8(value);
    }
  }
  // DEC station PROM repeats the address and checksum around a reversed copy (PMAD-AA §6.4; EK-D3SYS-PM §7.4).
  u32 checksum = 0;
  for (unsigned i = 0; i < station.size(); i += 2)
    checksum = (2 * checksum + station[i] + (u32(station[i + 1]) << 8)) % 0xffff;
  std::copy(station.begin(), station.end(), prom.begin());
  prom[6] = u8(checksum);
  prom[7] = u8(checksum >> 8);
  std::reverse_copy(prom.begin(), prom.begin() + 8, prom.begin() + 8);
  std::copy_n(prom.begin(), 8, prom.begin() + 16);
  const u8 pattern[] = {0xff, 0x00, 0x55, 0xaa, 0xff, 0x00, 0x55, 0xaa};
  std::copy_n(pattern, 8, prom.begin() + 24);
  return true;
}

#endif
