/* ES40 raw flash images.
 * Copyright (C) 2026 by the ES40 Emulator Project
 * Copyright (C) 2026 by gdwnldsKSC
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

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace es40_flash
{
  constexpr std::size_t image_size = 2 * 1024 * 1024;
  constexpr std::size_t srm_offset = 0x00010000;

  inline std::uint32_t read_le32(const unsigned char* p)
  {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
      (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
  }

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

  /** Check the Clipper SRM object and return the flash copy when requested. **/
  inline std::string read_clipper_firmware(const std::filesystem::path& path, bool programmed)
  {
    constexpr std::size_t partition = 0xe0000, header = 0x40;
    constexpr std::streamoff prefix = 0x200;
    std::string bytes;
    std::size_t offset = 0;
    if (programmed)
    {
      bytes = read_programmed_image(path);
      offset = srm_offset;
    }
    else
    {
      std::ifstream file(path, std::ios::binary | std::ios::ate);
      if (!file) throw std::runtime_error("Unable to open the ES40 SRM file.");
      const std::streamoff size = file.tellg();
      if (size < prefix + std::streamoff(header + 4) || size > prefix + std::streamoff(partition))
        throw std::runtime_error("Choose an ES40 SRM firmware file (cl67srmrom.exe).");
      bytes.resize(static_cast<std::size_t>(size - prefix));
      if (!file.seekg(prefix).read(bytes.data(), bytes.size()))
        throw std::runtime_error("Unable to read the ES40 SRM file.");
    }

    const auto* image = reinterpret_cast<const unsigned char*>(bytes.data() + offset);
    if (read_le32(image + 4) != 0xffaa0055 || std::memcmp(image + 0x14, "CPQ", 4) ||
        std::memcmp(image + 0x18, "67CLIPPE", 8) || std::memcmp(image + 0x20, "ALPH", 4) ||
        std::memcmp(image + 0x30, "SRM", 4))
      throw std::runtime_error("The firmware does not contain an AlphaServer ES40 (Clipper) SRM image.");
    const std::size_t length = read_le32(image + 0x2c);
    const std::size_t available = programmed ? partition : bytes.size();
    if (!length || length > available - header - 4)
      throw std::runtime_error("Invalid ES40 SRM image length.");

    // The 32-bit rotate-and-add checksum covers the header and payload, excluding padding.
    std::uint32_t checksum = 0;
    for (std::size_t i = 0; i < header + length; ++i)
      checksum = ((checksum << 1) | (checksum >> 31)) + image[i];
    if (checksum != read_le32(image + header + length))
      throw std::runtime_error("The ES40 SRM checksum failed.");
    if (!programmed) bytes.clear();
    return bytes;
  }

  /** All HX variants identify as PMAGB-BA (EK-TRBOC-MG, p. 5-2; EK-TCAAD-FS, Fig. 3-1). **/
  inline bool is_hx_rom(const std::uint8_t* image, std::size_t size)
  {
    return size == 128 * 1024 && !std::memcmp(image + 0xf8, "\x01\x04\x10\x01\x55\x00\xaa\xff", 8) &&
      !std::memcmp(image + 0x108, "DEC     PMAGB-BATCF0", 20);
  }

  struct Dec3000Firmware
  {
    static constexpr std::size_t chip_size = 256 * 1024;
    static constexpr std::size_t header_size = 0x40;
    const char* board;
    char system_module[9];
    std::uint32_t system_edit;
    char io_module[9];

    /** Validate a flash object and require the supported V7.0 edit for direct SRM. **/
    std::size_t body_length(unsigned bank, const std::vector<std::uint8_t>& image, bool direct_srm = true) const
    {
      if (bank != 0 && bank != 2) throw std::runtime_error("Boot firmware uses rom.flash0 and rom.flash2.");
      const std::string location = std::string(board) + " rom.flash" + std::to_string(bank);
      if (image.size() != chip_size) throw std::runtime_error(location + " requires a raw 256 KiB image.");

      const char* module = bank == 2 ? system_module : io_module;
      const char* object = bank == 2 ? "SYSTEM_ROM  " : "IO_ROM      ";
      const auto edit = bank == 2 ? system_edit : 0x21fU;
      // Packed TURBOchannel and ROM object headers (EK-D3SYS-PM, §13.3).
      if (read_le32(&image[4]) != 0xffaa0055 || std::memcmp(&image[0x10], "DEC     ", 8) ||
          std::memcmp(&image[0x18], module, 8) || std::memcmp(&image[0x20], "ALPH", 4) ||
          (image[0x29] & 0xf) != 1 || !image[0x2b] || std::memcmp(&image[0x30], object, 12) ||
          (direct_srm && (std::memcmp(&image[8], "V7.0    ", 8) || read_le32(&image[0x3c]) != edit))) {
        const std::string name(module, bank == 2 ? 8 : 7);
        if (!direct_srm)
          throw std::runtime_error(location + " requires a 256 KiB " + name + " image for EV4 pass 3.");
        char revision[16];
        std::snprintf(revision, sizeof(revision), "%c%03X", bank == 2 ? 'S' : 'I', unsigned(edit));
        throw std::runtime_error(location + " requires V7.0 " + name + " " + revision + " for EV4 pass 3.");
      }
      const std::size_t length = read_le32(&image[0x2c]);
      if (!length || (length & 3) || length > chip_size - header_size - 1)
        throw std::runtime_error(location + " has an invalid ROM object length.");

      // The rotate-and-add checksum occupies the last chip byte.
      std::uint8_t checksum = 0;
      for (std::size_t i = 0; i < header_size + length; ++i)
        checksum = static_cast<std::uint8_t>(((checksum << 1) | (checksum >> 7)) + image[i]);
      if (checksum != image.back()) throw std::runtime_error(location + " has an invalid firmware checksum.");
      return length;
    }
  };

  inline constexpr Dec3000Firmware pelican   { "Pelican",   "PELI_SYS", 0x889, "PELI_IO " };
  inline constexpr Dec3000Firmware sandpiper { "Sandpiper", "SAND_SYS", 0x887, "SAND_IO " };
  inline constexpr Dec3000Firmware flamingo  { "Flamingo",  "FLAM_SYS", 0x885, "FLAM_IO " };
}
