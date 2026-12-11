/* ES40 emulator -- DEC 3000-300 Pelican IOCTL flash, ESAR, SCC and TOY interfaces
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

#ifndef ES40_PELICAN_IOCTL_H
#define ES40_PELICAN_IOCTL_H

#include "base/HostWakeEvent.h"
#include "chipset/Am79C30A.h"
#include "chipset/DS1287A.h"
#include "chipset/Z85C30.h"
#include "emu/SystemComponent.h"
#include "chipset/TurboChannel.h"
#include "io/LK401.h"
#include "io/SerialListener.h"
#include "io/VSXXXMouse.h"
#include "network/Am7990.h"
#include "network/DecStationRom.h"
#include "system/IOCTLFlash.h"
#include <array>
#include <exception>
#include <memory>
#include <optional>
#include <thread>

class CNetworkBackend;

class PelicanIOCTL : public CSystemComponent
{
public:
  PelicanIOCTL(CConfigurator* cfg, TurboChannel::Slot connection, std::function<void()> clock_irq_changed);
  ~PelicanIOCTL() override;
  void init() override;
  KeyboardInput* keyboard_input() { return &keyboard; }
  MouseInput* mouse_input() { return &mouse; }
  bool interrupt() const;
  bool clock_interrupt() const { return rtc.interrupt(); }
  s64 clock_deadline_ns() const;
  void service_clock();
  void load_firmware(char* system_ram, char* io_ram) const;
  std::string snapshot_identity() const override;
  bool decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept override;
  u64 ReadMem(int index, u64 address, int dsize) override;
  void WriteMem(int index, u64 address, int dsize, u64 data) override;
  void ResetPCI() override;
  void start_threads() override;
  void stop_threads() override;
  void prepare_snapshot() override;
  void check_state() override;
  void flush_storage() override;
  int RestoreState(FILE* file) override;
  void finalize_restore() noexcept override;

private:
  unsigned selected_bank() const noexcept;
  u32 read_register(int index, u32 offset, u32 lanes);
  void write_register(int index, u32 offset, u32 value, u32 mask);
  void register_scc_state(unsigned chip);
  void register_keyboard_state();
  void register_clock_state();
  void register_isdn_state();
  u32 io_interrupts() const;
  void refresh_devices();
  u32 next_lance_poll_ns() const;
  void advance_lance(u64 elapsed_ns);
  void service_scc_dma();
  void advance_isdn(u64 elapsed_ns);
  void step_isdn_dma(unsigned slot);
  u64 lance_dma_address(u32 address, unsigned burst_offset);
  bool lance_read_word(u32 address, u16& value, unsigned burst_offset);
  bool lance_write_word(u32 address, u16 value, unsigned burst_offset);
  TurboChannel::Slot tc_slot;
  std::function<void()> update_clock_irq;
  void run_devices();

  // Each configured image corresponds to the literal SSR<9,7> chip select (EK-D3SYS-PM, §7.3.11).
  std::array<std::optional<IOCTLFlash>, 4> chips;
  DecStationRom station_rom{};
  std::unique_ptr<CNetworkBackend> ethernet_backend;
  Am7990 lance;
  bool lance_irq = false;
  u32 support = 0;
  u32 interrupt_mask = 0;
  u32 console_strap = 0;
  u32 dma_transmit_pointer = 0, dma_receive_pointer = 0, dma_interrupts = 0;
  u32 printer_transmit_pointer = 0;
  u32 isdn_dma_pointers[4]{}; // TX, next TX, RX, next RX; all bits encode PA<33:2> (EK-D3SYS-PM, §§7.3.6–9).
  bool isdn_next_valid[2]{};
  u32 isdn_tx_data = 0, isdn_rx_data = 0, isdn_rx_shift = 0;
  u32 lance_io_slot = 0, lance_dma_pointer = 0;
  u32 lance_poll_phase_ns = 0;
  u32 scc_dma_slot[2]{};
  std::array<Z85C30, 2> scc;
  std::unique_ptr<SerialListener> serial_listener;
  unsigned char comm_input[SerialListener::input_capacity]{};
  int comm_pos = 0, comm_size = 0;
  std::exception_ptr listener_error;
  DS1287A rtc;
  Am79C30A isdn;
  VSXXXMouse mouse;
  LK401 keyboard;
  std::thread device_thread;
  CHostWakeEvent device_wakeup;
  u64 serial_clock_ns = 0;
  std::chrono::steady_clock::time_point device_sample{};
};

#endif
