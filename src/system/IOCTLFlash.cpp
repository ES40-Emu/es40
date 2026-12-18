/* ES40 emulator -- DEC 3000 IOCTL flash interface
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
#include "system/IOCTLFlash.h"
#include <fstream>

static std::vector<u8> read_image(const char* path)
{
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file)
    FAILURE(Configuration, std::string("Cannot open IOCTL flash image: ") + path);
  if (file.tellg() != std::streamoff(Intel28F020::capacity))
    FAILURE(Configuration, std::string("IOCTL flash image must be a raw 256 KiB device: ") + path);
  std::vector<u8> image(Intel28F020::capacity);
  file.seekg(0);
  if (!file.read(reinterpret_cast<char*>(image.data()), Intel28F020::capacity))
    FAILURE(IO, std::string("Cannot read IOCTL flash image: ") + path);
  return image;
}

IOCTLFlash::IOCTLFlash(const char* path) : chip(read_image(path))
{
}

u32 IOCTLFlash::read_word(u32 offset, u32 support) const noexcept
{
  // SSR<26> selects one ROM byte at SSR<25:24>, otherwise IOCTL packs four bytes (EK-D3SYS-PM, §7.2).
  if (support & (1U << 26))
    return chip.read(offset + ((support >> 24) & 3));
  u32 word = 0;
  for (unsigned lane = 0; lane < 4; ++lane)
    word |= u32(chip.read(offset + lane)) << (lane * 8);
  return word;
}

u64 IOCTLFlash::image_hash() const noexcept
{
  u64 hash = U64(14695981039346656037);
  for (u8 byte : bytes())
    hash = (hash ^ byte) * U64(1099511628211);
  return hash;
}

static u32 flash_longword(const u8* bytes)
{
  return u32(bytes[0]) | (u32(bytes[1]) << 8) | (u32(bytes[2]) << 16) | (u32(bytes[3]) << 24);
}

void Dec3000Firmware::load(const std::optional<IOCTLFlash>& sys_chip, const std::optional<IOCTLFlash>& io_chip,
                           char* system_ram, char* io_ram) const
{
  constexpr size_t header = 0x40;
  auto body_length = [&](unsigned bank, const char* module, const char* object, u32 edit) {
    const auto& chip = bank == 2 ? sys_chip : io_chip;
    const u8* image = chip ? chip->bytes().data() : nullptr;
    // The V7 payload follows the packed TURBOchannel and ROM object headers (EK-D3SYS-PM, §13.3).
    if (!image || flash_longword(&image[4]) != 0xffaa0055 ||
        memcmp(&image[8], "V7.0    DEC     ", 16) || memcmp(&image[0x18], module, 8) ||
        memcmp(&image[0x20], "ALPH", 4) || (image[0x29] & 0xf) != 1 || image[0x2b] == 0 ||
        memcmp(&image[0x30], object, 12) || flash_longword(&image[0x3c]) != edit)
      FAILURE_3(Configuration, "%s direct SRM requires V7.0 %s for EV4 pass 3 in rom.flash%u", board, module, bank);
    const size_t length = flash_longword(&image[0x2c]);
    if (length == 0 || (length & 3) || length > Intel28F020::capacity - header - 1)
      FAILURE_2(Configuration, "Invalid %s ROM object length in rom.flash%u", board, bank);
    // DEC's 3000 V7.0 updaters store the rotate-and-add checksum in the last chip byte (EK-D3SYS-PM, §13.3).
    u8 checksum = 0;
    for (size_t index = 0; index < header + length; ++index)
      checksum = static_cast<u8>(((checksum << 1) | (checksum >> 7)) + image[index]);
    if (checksum != image[Intel28F020::capacity - 1])
      FAILURE_2(Configuration, "Invalid %s firmware checksum in rom.flash%u", board, bank);
    return length;
  };

  const size_t sys_length = body_length(2, system_module, "SYSTEM_ROM  ", system_edit);
  const size_t io_length = body_length(0, io_module, "IO_ROM      ", 0x21f);
  // The SROM clears low memory before loading the two flash objects (EK-D3SYS-PM, §14.1, Table 46).
  memset(system_ram + sys_length, 0, Intel28F020::capacity - sys_length);
  memset(io_ram + io_length, 0, Intel28F020::capacity - io_length);
  memcpy(system_ram, sys_chip->bytes().data() + header, sys_length);
  memcpy(io_ram, io_chip->bytes().data() + header, io_length);
}
