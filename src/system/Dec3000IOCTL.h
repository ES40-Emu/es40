/* ES40 emulator -- DEC 3000 IOCTL serial ports, real-time clock and battery-backed RAM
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

#ifndef ES40_DEC3000_IOCTL_H
#define ES40_DEC3000_IOCTL_H

#include "base/HostWakeEvent.h"
#include "chipset/Am79C30A.h"
#include "chipset/DS1287A.h"
#include "chipset/Z85C30.h"
#include "chipset/TurboChannel.h"
#include "emu/SystemComponent.h"
#include "io/LK401.h"
#include "io/QueuedInput.h"
#include "io/SerialListener.h"
#include "io/VSXXXMouse.h"
#include "network/Am7990.h"
#include "network/DecStationRom.h"
#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <exception>
#include <memory>
#include <optional>
#include <thread>

class CNetworkBackend;

class Dec3000IOCTL : public CSystemComponent, public QueuedInput
{
public:
  static constexpr u32 lance_reset_n = 1U << 8; // SSR<8> releases the LANCE from hard reset (EK-D3SYS-PM, §7.3.11).
  static constexpr u32 rtc_reset_n = 1U << 10; // SSR<10> releases the RTC from reset (EK-D3SYS-PM, §7.3.11).
  static constexpr u32 scc_reset_n = 1U << 11; // SSR<11> releases both SCCs from reset (EK-D3SYS-PM, §7.3.11).
  static constexpr u32 isdn_reset_n = 1U << 12; // SSR<12> releases the ISDN/audio chip from reset (EK-D3SYS-PM, §7.3.11).
  static constexpr u32 lance_dma_enable = 1U << 16;
  static constexpr u32 isdn_rx_enable = 1U << 19, isdn_tx_enable = 1U << 20;
  static constexpr u32 rom_controls = 7U << 24; // Byte mode and byte address (EK-D3SYS-PM, §§7.2, 7.3.11).
  static constexpr u32 comm_dma_enable = 3U << 30;
  static constexpr u32 printer_dma_enable = 3U << 28;
  static constexpr u32 common_support_mask = lance_reset_n | rtc_reset_n | scc_reset_n | isdn_reset_n
    | lance_dma_enable | isdn_rx_enable | isdn_tx_enable | rom_controls | comm_dma_enable;

  ~Dec3000IOCTL() override;
  void init() override;
  CNetworkBackend* network_backend() noexcept override { return ethernet_backend.get(); }
  KeyboardInput* keyboard_input() { return &keyboard; }
  MouseInput* mouse_input() { return &mouse; }
  InputResult queue_input(const InputEvent* events, size_t count, u64* batch_id = nullptr,
    const unsigned* expected_buttons = nullptr, size_t source = 0) override;
  bool input_status(u64 id, InputStatus& status) override;
  void release_input(size_t source) override;
  unsigned input_buttons(size_t source = 0) override;
  const char* mouse_name() const override { return "DEC VSXXX mouse"; }
  // Sandpiper and Flamingo drive the display from SSR<7:0> (EK-D3SYS-PM, section 7.3.11).
  u8 diagnostic_code() const { return static_cast<u8>(support); }
  void ResetPCI() override;
  void prepare_snapshot() override;
  int service_clock(std::chrono::steady_clock::time_point now, int budget);
  void start_threads() override;
  void stop_threads() override;
  void check_state() override;
  void flush_storage() override;
  int RestoreState(FILE* file) override;
  void finalize_restore() noexcept override;

protected:
  Dec3000IOCTL(CConfigurator* cfg, TurboChannel::Slot connection);
  static constexpr u32 lance_read_error = 1U << 16; // SIR read error for LANCE DMA (EK-D3SYS-PM, §§7.3.11–12).
  static constexpr u32 isdn_overrun = 1U << 20, isdn_rx_loaded = 1U << 21, isdn_tx_loaded = 1U << 22;
  static constexpr u32 common_dma_interrupts = 0xf0000000U | lance_read_error | isdn_overrun | isdn_rx_loaded | isdn_tx_loaded;

  enum Range {
    DenseROM, SparseROM, DenseCSR, SparseCSR, DenseSCC0, SparseSCC0, DenseSCC1, SparseSCC1,
    DenseTOY, SparseTOY, DenseESAR, SparseESAR, DenseLANCE, SparseLANCE, DenseISDN, SparseISDN,
    DenseSysROM, SparseSysROM
  };
  static bool is_sparse(int index);
  static bool is_scc(int index);
  static bool is_esar(int index) { return index == DenseESAR || index == SparseESAR; }
  static bool is_lance(int index) { return index == DenseLANCE || index == SparseLANCE; }
  static bool is_isdn(int index) { return index == DenseISDN || index == SparseISDN; }
  std::string station_rom_identity() const;
  void register_lance_io_registers();
  void register_lance();
  bool lance_selected() const;
  u16 read_lance(u32 offset) const;
  void write_lance(u32 offset, u32 value, u32 mask);
  void register_isdn_dma_registers();
  void register_isdn();
  u32 read_isdn(u32 offset, u32 lanes);
  void write_isdn(u32 offset, u32 value, u32 mask);
  void register_serial();
  u32 read_scc(int index, u32 offset, u32 lanes);
  void write_scc(int index, u32 offset, u32 value, u32 mask);
  static bool is_common_csr(u64 offset);
  u32 read_csr(u32 offset) const;
  void write_csr(u32 offset, u32 value, u32 mask);
  u32 io_interrupts() const;
  void service_scc_dma();
  static u64 ioctl_dma_address(u32 pointer);
  static u32 ioctl_dma_pointer(u64 address);
  void register_clock(const char* default_path, int dense, int sparse);
  void refresh_devices();
  void update_clock_irq(bool force = false);
  TurboChannel::Slot tc_slot;
  DecStationRom station_rom{};
  u32 support = 0;
  u32 interrupt_mask = 0;
  u32 console_strap = 0;
  u32 dma_interrupts = 0;
  u32 dma_transmit_pointer[2]{}, dma_receive_pointer[2]{};
  CHostWakeEvent device_wakeup;
  DS1287A rtc;
  std::chrono::steady_clock::time_point device_sample{};

private:
  u32 data_buffers[4]{}; // General-purpose IOCTL buffers 0–3 are 32-bit read/write registers (EK-D3SYS-PM, §7.3.10).
  Am79C30A isdn;
  u32 isdn_dma_pointers[4]{}; // TX, next TX, RX, next RX; all bits encode PA<33:2> (EK-D3SYS-PM, §§7.3.6–9).
  bool isdn_next_valid[2]{};
  u32 isdn_tx_data = 0, isdn_rx_data = 0, isdn_rx_shift = 0;
  void advance_isdn(u64 elapsed_ns);
  void step_isdn_dma(unsigned slot);

  std::unique_ptr<CNetworkBackend> ethernet_backend;
  Am7990 lance;
  bool lance_irq = false;
  u32 lance_io_slot = 0, lance_dma_pointer = 0;
  u32 lance_poll_phase_ns = 0;
  u32 next_lance_poll_ns() const;
  void advance_lance(u64 elapsed_ns);
  std::optional<u64> lance_dma_address(u32 address, unsigned burst_offset, bool write);
  bool lance_read_word(u32 address, u16& value, unsigned burst_offset);
  bool lance_write_word(u32 address, u16 value, unsigned burst_offset);

  struct SerialPort {
    std::unique_ptr<SerialListener> listener;
    unsigned char input[SerialListener::input_capacity]{};
    int pos = 0, size = 0;
  };
  std::array<SerialPort, 2> ports;
  std::array<Z85C30, 2> scc;
  std::atomic<u64> cpu_instructions{0};
  std::array<std::array<u64, 2>, 2> tx_ready_instruction{};
  void schedule_tx(unsigned number, Z85C30::Channel channel, u64 instruction);
  u64 tx_elapsed_ns(unsigned number, Z85C30::Channel channel, u64 elapsed) const;
  u32 scc_dma_slot[2]{};
  VSXXXMouse mouse;
  LK401 keyboard;
  struct QueuedEvent {
    InputEvent event;
    size_t source, tag;
  };
  std::deque<QueuedEvent> input_queue;
  void cancel_input(InputEvent::Type type, size_t source = INPUT_SOURCES);
  void service_input();
  u64 serial_clock_ns = 0;
  std::thread device_thread;
  std::exception_ptr listener_error;

  static unsigned scc_number(int index);
  void register_scc_state(unsigned chip);
  void register_keyboard_state();
  void service_scc_dma(unsigned number);
  bool interrupt() const;
  void run_devices();
  s64 clock_deadline_ns() const;
  bool clock_irq_asserted = false;
  std::atomic<s64> deadline_ns{0}; // 0 when disarmed, -1 while IRQ1 is awaiting acknowledgement.
};

#endif
