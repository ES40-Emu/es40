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
#include <algorithm>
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
  case 0x81: return &state.first_addr[state.byte_index];
  case 0x82: return &state.second_addr[state.byte_index];
  case 0x83: return &state.tx_addr[state.byte_index];
  case 0x85: return &state.tx_count[state.byte_index];
  case 0x8c: return &state.first_addr[3];
  case 0x8d: return &state.second_addr[3];
  case 0x8e: return &state.dlc_mode3;
  case 0x86: return &state.dlc_mode1;
  case 0x8f: return &state.dlc_mode4;
  default: return nullptr;
  }
}

unsigned Am79C30A::sequence_length() const
{
  switch (state.command) {
  case 0x66: case 0x83: case 0x85: case 0x89: return 2;
  case 0x81: case 0x82: return 3;
  default: return 1;
  }
}

bool Am79C30A::valid_state() const
{
  return state.byte_index < sequence_length() && state.phase_ns < frame_ns && state.d_tick < 4 &&
         state.d_tx_size <= sizeof(state.d_tx) && state.d_size <= sizeof(state.d_packet) &&
         state.d_sent <= state.d_size && state.d_count <= sizeof(state.d_rx) && state.d_head < sizeof(state.d_rx);
}

u8 Am79C30A::read(unsigned reg)
{
  if (reg == 0)
    return std::exchange(state.ir, u8(0)); // Reading IR acknowledges the interrupt (AMD 09893H, p. 10).
  if (reg == 1) {
    if (state.command == 0x91) return state.asr;
    if (state.command == 0x89) {
      const u8 result = state.byte_index ? 0 : state.rx_length;
      if (state.byte_index) {
        state.rx_length = 0;
        state.dsr1 &= ~3;
      }
      state.byte_index ^= 1;
      return result;
    }
    if (const u8* value = indirect()) {
      const u8 result = *value;
      state.byte_index = u8((state.byte_index + 1) % sequence_length());
      return result;
    }
  }
  if (reg == 2)
    return std::exchange(state.dsr1, u8(0)) | ((state.liu[2] & 7) << 3) | (state.d_sent < state.d_size ? 4 : 0);
  if (reg == 4 && state.d_count) {
    const u8 value = state.d_rx[state.d_head];
    state.d_head = (state.d_head + 1) & 7;
    state.rx_notify = --state.d_count != 0;
    if (!state.d_count && state.d_sent == state.d_size) {
      state.dsr2 |= 1;
      if (state.dlc_mode3 & 4) state.ir |= 0x40;
    }
    return value;
  }
  if (reg == 5 || reg == 6)
    return state.rx[reg - 5];
  if (reg == 7)
    return std::exchange(state.dsr2, u8(0)) | (state.d_tx_size < 8 ? 0x10 : 0) | (state.d_count ? 2 : 0);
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
      if (state.command == 0x85 && state.byte_index == 1)
        start_d_loop(); // Writing the high DTCR byte starts transmission (AMD 09893H, p. 39).
      state.byte_index = u8((state.byte_index + 1) % sequence_length());
      if (state.command == 0x21 && !next_frame_ns()) {
        state.ir = 0;
        state.phase_ns = 0;
        state.d_tx_size = state.d_size = state.d_sent = state.d_count = state.d_tick = 0;
        state.rx_notify = false;
      }
    }
  } else if (reg == 4 && state.d_tx_size < sizeof(state.d_tx)) {
    state.d_tx[state.d_tx_size++] = value;
  } else if (reg == 5 || reg == 6) {
    state.tx[reg - 5] = value;
  }
}

void Am79C30A::start_d_loop()
{
  const unsigned length = state.tx_count[0] | (unsigned(state.tx_count[1]) << 8);
  if (!next_frame_ns() || !(state.liu[2] & 2) || !length || length > state.d_tx_size)
    return; // Stub supports a preloaded short frame in local LIU loopback only (AMD 09893H, pp. 20, 39).
  const unsigned prefix = (state.dlc_mode1 & 4) ? 2 : 0;
  std::copy_n(state.tx_addr, prefix, state.d_packet);
  std::copy_n(state.d_tx, length, state.d_packet + prefix);
  std::move(state.d_tx + length, state.d_tx + state.d_tx_size, state.d_tx);
  state.d_tx_size -= u8(length);
  state.d_size = u8(length + prefix);
  state.d_sent = state.d_tick = 0;
  const unsigned enabled = state.dlc_mode1 >> 4;
  if (enabled) {
    for (unsigned index = 0; index < 4; ++index) {
      if (!(enabled & (1U << index))) continue;
      const u8 mask = state.dlc_mode4 & 0x40 ? 0xff : 0xfd;
      const bool first = !((state.d_packet[0] ^ state.first_addr[index]) & mask);
      const bool second = state.d_size >= 2 && state.d_packet[1] == state.second_addr[index];
      if (state.dlc_mode4 & 0x20 ? (state.dlc_mode4 & 0x80 ? second : first) : first && second) {
        state.asr = u8(1 << index);
        return;
      }
    }
    state.d_size = 0;
  }
}

void Am79C30A::receive_d_byte()
{
  if (state.d_sent >= state.d_size) return;
  const u8 byte = state.d_packet[state.d_sent++];
  if (state.d_sent == 2) {
    state.dsr1 |= 1;
    if (state.dlc_mode3 & 1) state.ir |= 4;
  }
  if (state.d_count < sizeof(state.d_rx)) {
    state.d_rx[(state.d_head + state.d_count++) & 7] = byte;
    if (state.dlc_mode3 & 8) state.ir |= 0x40;
    if ((state.dlc_mode1 & 2) && state.d_count >= (1U << (state.dlc_mode4 & 3))) state.ir |= 2;
  }
  if (state.d_sent == state.d_size) {
    state.tx_count[0] = state.tx_count[1] = 0;
    state.rx_length = state.d_size;
    state.dsr1 |= 0x42;
    state.dsr2 |= 8;
    if ((state.dlc_mode1 & 8) || (state.dlc_mode3 & 2)) state.ir |= 4;
    if (state.dlc_mode3 & 0x10) state.ir |= 0x40;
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

u32 Am79C30A::frame(u32 sbp_tx)
{
  const u8 silence = (state.map_mode[0] & 1) ? 0xd5 : 0xff;
  u8 samples[9]{};
  samples[3] = silence;
  for (unsigned slot = 0; slot < 3; ++slot)
    samples[6 + slot] = u8(sbp_tx >> (16 - 8 * slot)); // Bd, Be, Bf in serial frame order (AMD 09893H, Fig. 5).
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
  u32 sbp_rx = 0;
  for (unsigned slot = 0; slot < 3; ++slot)
    sbp_rx = (sbp_rx << 8) | samples[source_for(6 + slot)];
  return sbp_rx;
}

u32 Am79C30A::next_frame_ns() const
{
  const unsigned mode = state.init & 3;
  return mode == 1 || mode == 2 ? frame_ns - state.phase_ns : 0;
}

bool Am79C30A::advance(u64 elapsed_ns, u32 sbp_tx, u32& sbp_rx)
{
  const u32 remaining = next_frame_ns();
  if (!remaining)
    return false;
  if (elapsed_ns < remaining) {
    state.phase_ns += u32(elapsed_ns);
    return false;
  }
  state.phase_ns = u32((elapsed_ns - remaining) % frame_ns);
  sbp_rx = frame(sbp_tx);
  if (state.d_sent < state.d_size) {
    const u64 ticks = state.d_tick + 1 + (elapsed_ns - remaining) / frame_ns;
    state.d_tick = u8(ticks % 4); // Two D-channel bits per 125 µs frame (AMD 09893H, Fig. 1).
    for (u64 bytes = ticks / 4; bytes && state.d_sent < state.d_size; --bytes)
      receive_d_byte();
  }
  if (state.rx_notify) {
    state.rx_notify = false;
    if (state.d_count && (state.dlc_mode3 & 8)) state.ir |= 0x40;
    if ((state.dlc_mode1 & 2) && state.d_count >= (1U << (state.dlc_mode4 & 3))) state.ir |= 2;
  }
  return true;
}
