/* ES40 emulator -- AMD Am79C30A digital subscriber controller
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

#include "Am79C30A.h"
#include <utility>

u8* Am79C30A::indirect()
{
  // CR selects a chip register for subsequent DR accesses (AMD 09893H, Tables 6–7).
  if (state.command >= 0xa2 && state.command <= 0xa4)
    return &state.liu[state.command - 0xa2];
  if (state.command >= 0x41 && state.command <= 0x44)
    return &state.mux[state.command - 0x41];
  switch (state.command) {
  case 0x21: return &state.init;
  case 0x66: return &state.sidetone[state.byte_index];
  case 0x69: case 0x6a: return &state.map_mode[state.command - 0x69];
  case 0x6c: return &state.map_mode[2];
  case 0x86: return &state.dlc_mode1;
  case 0x8f: return &state.dlc_mode4;
  default: return nullptr;
  }
}

u8 Am79C30A::read(unsigned reg)
{
  if (reg == 0)
    return std::exchange(state.ir, u8(0)); // Reading IR acknowledges the interrupt (AMD 09893H, p. 10).
  if (reg == 1) {
    if (const u8* value = indirect()) {
      const u8 result = *value;
      if (state.command == 0x66)
        state.byte_index ^= 1;
      return result;
    }
  }
  if (reg == 5 || reg == 6)
    return state.rx[reg - 5];
  if (reg == 7)
    return 0x10; // Empty D-channel transmitter, no line attached (AMD 09893H, Table 46).
  return 0;
}

void Am79C30A::write(unsigned reg, u8 value)
{
  if (reg == 0) {
    state.command = value;
    state.byte_index = 0;
  } else if (reg == 1) {
    if (u8* target = indirect()) {
      switch (state.command) {
      case 0xa2: value &= 0x0f; break; // LPR contains four priority bits (AMD 09893H, Table 11).
      case 0xa3: case 0xa4: case 0x6a: case 0x6c: value &= 0x7f; break;
      case 0x44: value &= 0x38; break;
      }
      *target = value;
      if (state.command == 0x66)
        state.byte_index ^= 1;
      if (state.command == 0x21 && !next_frame_ns()) {
        state.ir = 0;
        state.phase_ns = 0;
      }
    }
  } else if (reg == 5 || reg == 6) {
    state.tx[reg - 5] = value;
  }
}

unsigned Am79C30A::source_for(unsigned channel) const
{
  // Each MCR joins two ports in both directions; MCR3 has priority (AMD 09893H, Table 18 and p. 22).
  for (int index = 2; index >= 0; --index) {
    const unsigned left = state.mux[index] >> 4, right = state.mux[index] & 15;
    if (left == channel && right && right <= 8) return right;
    if (right == channel && left && left <= 8) return left;
  }
  return 0;
}

static u8 reverse_octet(u8 value)
{
  value = ((value & 0x55) << 1) | ((value >> 1) & 0x55);
  value = ((value & 0x33) << 2) | ((value >> 2) & 0x33);
  return u8((value << 4) | (value >> 4));
}

void Am79C30A::frame()
{
  const u8 silence = (state.map_mode[0] & 1) ? 0xd5 : 0xff;
  u8 samples[9]{};
  samples[3] = silence;
  for (unsigned port = 0; port < 2; ++port)
    samples[4 + port] = state.mux[3] & (0x10 << port) ? reverse_octet(state.tx[port]) : state.tx[port];
  // Stub MAP loopbacks return the routed sample without analog filters or gain (AMD 09893H, pp. 31–33).
  if ((state.init & 3) == 1 && ((state.map_mode[0] & 0x80) || (state.map_mode[2] & 4)))
    samples[3] = samples[source_for(3)];
  for (unsigned port = 0; port < 2; ++port) {
    const unsigned source = source_for(4 + port);
    if (!source)
      continue;
    state.rx[port] = state.mux[3] & (0x10 << port) ? reverse_octet(samples[source]) : samples[source];
    if (state.mux[3] & 8)
      state.ir |= 0x10; // Bb/Bc byte available (AMD 09893H, Tables 4 and 19).
  }
}

u32 Am79C30A::next_frame_ns() const
{
  const unsigned mode = state.init & 3;
  return mode == 1 || mode == 2 ? frame_ns - state.phase_ns : 0;
}

void Am79C30A::advance(u64 elapsed_ns)
{
  const u32 remaining = next_frame_ns();
  if (!remaining)
    return;
  if (elapsed_ns < remaining) {
    state.phase_ns += u32(elapsed_ns);
    return;
  }
  state.phase_ns = u32((elapsed_ns - remaining) % frame_ns);
  frame();
}
