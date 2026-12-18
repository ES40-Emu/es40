/* ES40 emulator -- unimplemented graphics access reporting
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

#ifndef ES40_GRAPHICS_ACCESS_H
#define ES40_GRAPHICS_ACCESS_H

#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <tuple>

using GraphicsAccessSet = std::set<std::tuple<std::string, std::uint32_t, bool>>;

// Report once per card and return the message for any device-specific trace.
inline std::string report_graphics_access(const char* device, GraphicsAccessSet& seen, unsigned& printed,
  const char* what, std::uint32_t index, std::uint32_t value, bool write)
{
  if (!seen.emplace(what, index, write).second)
    return {};

  char text[192];
  if (write)
    snprintf(text, sizeof text, "Unimplemented %s write at 0x%x (value 0x%x)",
      what, index, value);
  else
    snprintf(text, sizeof text, "Unimplemented %s read at 0x%x", what, index);

  // Bounded so an unmodeled aperture cannot flood the console.
  if (printed < 256)
    printf("%s: %s.\n", device, text);
  else if (printed == 256)
    printf("%s: Further unimplemented accesses are not printed.\n", device);
  if (printed <= 256)
    ++printed;
  return text;
}

#endif
