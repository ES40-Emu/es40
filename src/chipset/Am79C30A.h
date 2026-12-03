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

#ifndef ES40_AM79C30A_H
#define ES40_AM79C30A_H

#include <cstdint>
#include "datatypes.h"

class Am79C30A
{
public:
  struct State {
    u8 command = 0, init = 0;
    u8 liu[3]{}, mux[4]{}, map_mode[3]{}, sidetone[2]{}, byte_index = 0;
    u8 tx[2]{}, rx[2]{}, ir = 0;
    u32 phase_ns = 0;
    u8 dlc_mode1 = 0, dlc_mode3 = 3, dlc_mode4 = 0;
    u8 first_addr[4]{}, second_addr[4]{}, tx_addr[2]{}, tx_count[2]{};
    u8 d_tx[8]{}, d_tx_size = 0, d_packet[10]{}, d_size = 0, d_sent = 0, d_tick = 0;
    u8 d_rx[8]{}, d_head = 0, d_count = 0, dsr1 = 0, dsr2 = 0, asr = 0, rx_length = 0;
    bool rx_notify = false;
  } state;

  void reset() { state = {}; }
  u8 read(unsigned reg);
  void write(unsigned reg, u8 value);
  bool advance(u64 elapsed_ns, u32 sbp_tx, u32& sbp_rx);
  bool interrupt() const { return state.ir && !(state.init & 4); }
  u32 next_frame_ns() const;
  bool valid_state() const;
  static constexpr u32 frame_ns = 125000; // The codec and MPI use 8 kHz frames (AMD 09893H, pp. 10–12).

private:
  u8* indirect();
  unsigned source_for(unsigned channel) const;
  unsigned sequence_length() const;
  void start_d_loop();
  void receive_d_byte();
  u32 frame(u32 sbp_tx);
};

#endif
