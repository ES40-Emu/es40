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

#ifndef ES40_IOCTL_FLASH_H
#define ES40_IOCTL_FLASH_H

#include "chipset/Intel28F020.h"
#include "system/FlashImage.h"
#include <optional>

class IOCTLFlash
{
public:
  explicit IOCTLFlash(const char* path);
  u8 read_byte(u32 offset) const noexcept { return chip.read(offset); }
  u32 read_word(u32 offset, u32 support) const noexcept;
  u64 image_hash() const noexcept;
  const std::vector<u8>& bytes() const noexcept { return chip.bytes(); }

private:
  Intel28F020 chip;
};

void dec3000_load_firmware(const es40_flash::Dec3000Firmware& firmware,
                           const std::optional<IOCTLFlash>& sys_chip, const std::optional<IOCTLFlash>& io_chip,
                           char* system_ram, char* io_ram);

#endif
