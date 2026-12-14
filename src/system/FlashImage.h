/* ES40 raw flash images.
 * Copyright (C) 2026 by the ES40 Emulator Project
 * SPDX-License-Identifier: BSD-1-Clause
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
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
#pragma once

#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace es40_flash
{
  constexpr std::size_t image_size = 2 * 1024 * 1024;
  constexpr std::size_t srm_offset = 0x00010000;

  // The CPQ signature in the SRM partition includes the terminating zero.
  inline bool has_boot_firmware(const void* image, std::size_t size)
  {
    return size == image_size &&
      std::memcmp(static_cast<const unsigned char*>(image) + srm_offset + 0x14, "CPQ", 4) == 0;
  }

  inline std::string read_programmed_image(const std::filesystem::path& path)
  {
    if (!std::filesystem::is_regular_file(path))
      throw std::runtime_error("Unable to open the ES40 flash image. Choose an existing file.");
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Unable to open the ES40 flash image.");
    if (file.tellg() != image_size)
      throw std::runtime_error("Choose a raw 2 MiB ES40 flash image.");
    std::string bytes(image_size, '\0');
    if (!file.seekg(0).read(bytes.data(), bytes.size()))
      throw std::runtime_error("Unable to read the ES40 flash image.");
    if (!has_boot_firmware(bytes.data(), bytes.size()))
      throw std::runtime_error("The flash image has no SRM firmware signature. Choose a programmed ES40 image.");
    return bytes;
  }
}
