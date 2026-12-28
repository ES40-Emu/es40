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

void dec3000_load_firmware(const es40_flash::Dec3000Firmware& firmware,
                           const std::optional<IOCTLFlash>& sys_chip, const std::optional<IOCTLFlash>& io_chip,
                           char* system_ram, char* io_ram)
{
  static_assert(Intel28F020::capacity == es40_flash::Dec3000Firmware::chip_size);
  if (!sys_chip || !io_chip)
    FAILURE_2(Configuration, "%s direct SRM requires rom.flash%u", firmware.board, sys_chip ? 0U : 2U);

  try {
    const size_t sys_length = firmware.body_length(2, sys_chip->bytes());
    const size_t io_length = firmware.body_length(0, io_chip->bytes());
    // Validate both objects before changing low memory (EK-D3SYS-PM, §14.1).
    memset(system_ram + sys_length, 0, firmware.chip_size - sys_length);
    memset(io_ram + io_length, 0, firmware.chip_size - io_length);
    memcpy(system_ram, sys_chip->bytes().data() + firmware.header_size, sys_length);
    memcpy(io_ram, io_chip->bytes().data() + firmware.header_size, io_length);
  } catch (const std::runtime_error& error) {
    FAILURE(Configuration, error.what());
  }
}
