/* ES40 emulator -- DEC 7000/10000 AXP KN7AA console UARTs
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

#ifndef ES40_RUBY_SERIAL_H
#define ES40_RUBY_SERIAL_H

#include "system/System.h"
#include "config/Configurator.h"
#include "chipset/Z85C30.h"
#include "io/SerialListener.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>

class RubySerial final : public CSystemComponent
{
  using Channel = Z85C30::Channel;

public:
  RubySerial(CConfigurator* cfg, CSystem* system, bool primary = true)
    : CSystemComponent(cfg, system)
  {
    // B control, B data, A control, A data (EK-KN7AA-TM, Table 7-2).
    for (int i = 0; i < 3; ++i) {
      if (primary) system->RegisterMemory(this, i, U64(0x3f4000000) + i * 0x800000, 0x100);
      register_duart(i);
    }
  }

  void select(RubySerial& local) { selected = &local; }

  void init() override
  {
    if (auto* port = myCfg->find_direct_child("onboard.scc0.a")) {
      if (port->get_bool_value("disabled") ||
          port->get_bool_value("null_attach"))
        return;
      listener = std::make_unique<SerialListener>(0, "UART0A");
      listener->open(port, "onboard.scc0.a(serial)", false);
    }
    duart[0].set_transmit([this](Channel channel, u8 value) {
      if (channel != Channel::A || (duart[0].state().channels[0].wr[14] & 0x10))
        return; // Local loopback disconnects the terminal during self-test.
      if (listener)
        listener->write(reinterpret_cast<const char*>(&value), 1);
      else {
        std::putchar(value);
        std::fflush(stdout);
      }
    });
  }

  bool decodes_memory_access(int, u64 offset, int bits,
                             bool) const noexcept override
  {
    return (bits == 32 || bits == 64) && !(offset & 63);
  }

  u64 ReadMem(int index, u64 offset, int) override
  {
    if (selected != this) return selected->ReadMem(index, offset, 32);
    const auto channel = (offset & 0x80) ? Channel::A : Channel::B;
    if (index == 0 && channel == Channel::A)
      receive();
    return (offset & 0x40) ? duart[index].read_data(channel)
                           : duart[index].read_control(channel);
  }

  void WriteMem(int index, u64 offset, int, u64 data) override
  {
    if (selected != this) return selected->WriteMem(index, offset, 32, data);
    const auto channel = (offset & 0x80) ? Channel::A : Channel::B;
    if (offset & 0x40)
      duart[index].write_data(channel, u8(data));
    else
      duart[index].write_control(channel, u8(data));
  }

  bool listening() const noexcept { return listener != nullptr; }

  void check_state() override
  {
    if (listener)
      listener->check_break(*cSystem);
  }

  u8 interrupts() const
  {
    // Only DUART0 and DUART1 appear in Gbus$Intr (EK-KN7AA-TM, Table 7-6).
    return (duart[0].interrupt() ? 1 : 0) | (duart[1].interrupt() ? 2 : 0);
  }

  template<class OnCtrlP>
  bool poll_console(OnCtrlP on_ctrl_p)
  {
    if (!listener || std::chrono::steady_clock::now() < next_poll)
      return false;
    bool ctrl_p = false;
    next_poll = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
    const bool connected = listener->service_connection();
    std::lock_guard<std::recursive_mutex> lock(cSystem->get_device_bus_mutex());
    if (!connected)
      pos = size = 0;
    else if (pos == size) {
      pos = 0;
      size = listener->read_input(input);
      // UART2A monitors a copy of the line. UART0A still receives the
      // character even when the CPU takes a halt (CPU manual, 5.1.5.1).
      ctrl_p = std::memchr(input, 0x10, size) != nullptr;
    }
    receive();
    // Latch Ctrl/P before the CPU reads UART0A.
    return ctrl_p && on_ctrl_p();
  }

  void ResetPCI() override
  {
    for (auto& chip : duart)
      chip.reset();
    pos = size = 0;
  }

  int RestoreState(FILE* file) override
  {
    if (CSystemComponent::RestoreState(file))
      return -1;
    for (const auto& chip : duart)
      if (!chip.valid_state())
        return -1;
    pos = size = 0;
    return 0;
  }

private:
  void receive()
  {
    if (pos < size && duart[0].can_receive(Channel::A))
      duart[0].receive(Channel::A, input[pos++]);
  }

  void register_duart(int i)
  {
    auto& chip = duart[i].state();
    save_item(chip.pointer, "scc.pointer", i);
    save_item(chip.vector, "scc.vector", i);
    save_item(chip.wr9, "scc.wr9", i);
    save_item(chip.in_service, "scc.in_service", i);
    using Port = Z85C30::ChannelState;
    auto& ports = chip.channels;
    save_item(ports, &Port::wr, "scc.wr", i);
    save_item(ports, &Port::wr7_prime, "scc.wr7_prime", i);
    save_item(ports, &Port::rx, "scc.rx", i);
    save_item(ports, &Port::count, "scc.count", i);
    save_item(ports, &Port::rx_errors, "scc.rx_errors", i);
    save_item(ports, &Port::overrun, "scc.overrun", i);
    save_item(ports, &Port::rx_locked, "scc.rx_locked", i);
    save_item(ports, &Port::last_rx, "scc.last_rx", i);
    save_item(ports, &Port::tx, "scc.tx", i);
    save_item(ports, &Port::tx_full, "scc.tx_full", i);
    save_item(ports, &Port::tx_pending, "scc.tx_pending", i);
    save_item(ports, &Port::rx_first, "scc.rx_first", i);
    save_item(ports, &Port::underrun, "scc.underrun", i);
  }

  RubySerial* selected = this;
  Z85C30 duart[3];
  std::unique_ptr<SerialListener> listener;
  unsigned char input[SerialListener::input_capacity];
  int pos = 0, size = 0;
  std::chrono::steady_clock::time_point next_poll{};
};

#endif
