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

#include "StdAfx.h"
#include "CPU/AlphaCPU.h"
#include "network/NetworkBackend.h"
#include "system/Dec3000IOCTL.h"
#include <algorithm>
#include <utility>

static constexpr Z85C30::Channel scc_channels[] = {Z85C30::Channel::A, Z85C30::Channel::B};
static constexpr u32 scc0_interrupt = 1U << 6; // SIR<6> and SIR<7> are the SCC0 and SCC1 interrupt pins (EK-D3SYS-PM, §7.3.12).
static constexpr u32 scc1_interrupt = 1U << 7;
static constexpr u32 lance_interrupt = 1U << 8; // SIR<8> follows the Ethernet interrupt pin (EK-D3SYS-PM, §7.3.12).
static constexpr u32 receive_overrun = 1U << 28, receive_half_page = 1U << 29;
static constexpr u32 transmit_read_error = 1U << 30, transmit_page_end = 1U << 31;

Dec3000IOCTL::Dec3000IOCTL(CConfigurator* cfg, TurboChannel::Slot connection)
  : CSystemComponent(cfg, &connection.system()), tc_slot(connection),
  lance([this](u32 addr, u16& word, unsigned offset) { return lance_read_word(addr, word, offset); },
        [this](u32 addr, u16 word, unsigned offset) { return lance_write_word(addr, word, offset); },
        [this](bool asserted) { lance_irq = asserted; },
        [this](const u8* frame, size_t length) { if (ethernet_backend) ethernet_backend->send(frame, int(length)); })
{
  // Each ESAR octet drives D<7:0> of one longword on both boards (EK-D3SYS-PM, §7.4, Tables 19–20).
  tc_slot.map_pair(this, DenseESAR, SparseESAR, 0x80000, station_rom.size() * 4);
  save_item(data_buffers, "data_buffers");
}

Dec3000IOCTL::~Dec3000IOCTL()
{
  try {
    flush_storage();
  } catch (const CException& error) {
    printf("%%RTC-F-NOSAVE: %s\n", error.displayText().c_str());
  }
}

bool Dec3000IOCTL::is_sparse(int index)
{
  return index == SparseROM || index == SparseSysROM || index == SparseCSR || index == SparseSCC0 || index == SparseSCC1
      || index == SparseTOY || index == SparseESAR || index == SparseLANCE || index == SparseISDN;
}

bool Dec3000IOCTL::is_scc(int index)
{
  return index == DenseSCC0 || index == SparseSCC0 || index == DenseSCC1 || index == SparseSCC1;
}

unsigned Dec3000IOCTL::scc_number(int index)
{
  return (index == DenseSCC1 || index == SparseSCC1) ? 1 : 0;
}

void Dec3000IOCTL::register_lance_io_registers()
{
  save_item(lance_io_slot, "lance.io_slot");
  save_item(lance_dma_pointer, "lance.dma_pointer");
}

void Dec3000IOCTL::register_lance()
{
  // RDP and RAP occupy adjacent dense longwords (EK-D3SYS-PM, §7.5, Tables 21–22).
  tc_slot.map_pair(this, DenseLANCE, SparseLANCE, 0xc0000, 8);
  register_lance_io_registers();
  save_item(lance_poll_phase_ns, "lance.poll_phase_ns");
  save_item(lance.state.rap, "lance.rap");
  save_item(lance.state.csr, "lance.csr");
  save_item(lance.state.mode, "lance.mode");
  save_item(lance.state.mac, "lance.mac");
  save_item(lance.state.filter, "lance.filter");
  save_item(lance.state.rx.address, "lance.rx.address");
  save_item(lance.state.rx.count, "lance.rx.count");
  save_item(lance.state.rx.current, "lance.rx.current");
  save_item(lance.state.tx.address, "lance.tx.address");
  save_item(lance.state.tx.count, "lance.tx.count");
  save_item(lance.state.tx.current, "lance.tx.current");
  save_item(lance.state.loop_carrier_lost, "lance.loop_carrier_lost");
}

bool Dec3000IOCTL::lance_selected() const
{
  return (support & lance_reset_n) && lance_io_slot == 3; // Slot 3, hardware address zero (EK-D3SYS-PM, §§7.3.11, 7.3.17).
}

u16 Dec3000IOCTL::read_lance(u32 offset) const
{
  return offset ? lance.read_rap() : lance.read_rdp();
}

void Dec3000IOCTL::write_lance(u32 offset, u32 value, u32 mask)
{
  if ((mask & 0xffff) != 0xffff)
    return; // LANCE programmed I/O transfers a word on D<15:0> (EK-D3SYS-PM, §9.5.2.2).
  if (offset) {
    lance.write_rap(u16(value));
    return;
  }
  const bool was_polling = next_lance_poll_ns() != 0;
  lance.write_rdp(u16(value));
  if (!was_polling && next_lance_poll_ns()) {
    lance_poll_phase_ns = 0;
    device_wakeup.notify();
  }
}

void Dec3000IOCTL::register_isdn_dma_registers()
{
  save_item(isdn_dma_pointers, "isdn.dma_pointers");
  save_item(isdn_next_valid, "isdn.next_valid");
  save_item(isdn_tx_data, "isdn.tx_data");
  save_item(isdn_rx_data, "isdn.rx_data");
}

void Dec3000IOCTL::register_isdn()
{
  tc_slot.map_pair(this, DenseISDN, SparseISDN, 0x240000, 8 * 4); // Eight direct registers (EK-D3SYS-PM, Tables 27 and 29).
  register_isdn_dma_registers();
  save_item(isdn_rx_shift, "isdn.rx_shift");
  auto& codec = isdn.state;
  save_item(codec.command, "isdn.command");
  save_item(codec.init, "isdn.init");
  save_item(codec.liu, "isdn.liu");
  save_item(codec.mux, "isdn.mux");
  save_item(codec.map_mode, "isdn.map_mode");
  save_item(codec.sidetone, "isdn.sidetone");
  save_item(codec.byte_index, "isdn.byte_index");
  save_item(codec.tx, "isdn.tx");
  save_item(codec.rx, "isdn.rx");
  save_item(codec.ir, "isdn.ir");
  save_item(codec.phase_ns, "isdn.phase_ns");
  save_item(codec.dlc_mode1, "isdn.dlc_mode1");
  save_item(codec.dlc_mode3, "isdn.dlc_mode3");
  save_item(codec.first_addr, "isdn.first_addr");
  save_item(codec.second_addr, "isdn.second_addr");
  save_item(codec.tx_addr, "isdn.tx_addr");
  save_item(codec.tx_count, "isdn.tx_count");
  save_item(codec.d_tx, "isdn.d_tx");
  save_item(codec.d_tx_size, "isdn.d_tx_size");
  save_item(codec.d_packet, "isdn.d_packet");
  save_item(codec.d_size, "isdn.d_size");
  save_item(codec.d_sent, "isdn.d_sent");
  save_item(codec.d_tick, "isdn.d_tick");
  save_item(codec.d_rx, "isdn.d_rx");
  save_item(codec.d_head, "isdn.d_head");
  save_item(codec.d_count, "isdn.d_count");
  save_item(codec.dsr1, "isdn.dsr1");
  save_item(codec.dsr2, "isdn.dsr2");
  save_item(codec.asr, "isdn.asr");
  save_item(codec.rx_length, "isdn.rx_length");
  save_item(codec.rx_notify, "isdn.rx_notify");
  save_item(codec.dlc_mode4, "isdn.dlc_mode4");
}

u32 Dec3000IOCTL::read_isdn(u32 offset, u32 lanes)
{
  return (support & isdn_reset_n) && (lanes & 0xff00) ? u32(isdn.read(offset >> 2)) << 8 : 0; // Codec PIO uses byte 1 (EK-D3SYS-PM, §9.5.2.8).
}

void Dec3000IOCTL::write_isdn(u32 offset, u32 value, u32 mask)
{
  if ((support & isdn_reset_n) && (mask & 0xff00)) {
    isdn.write(offset >> 2, u8(value >> 8));
    device_wakeup.notify();
  }
}

void Dec3000IOCTL::register_serial()
{
  tc_slot.map_pair(this, DenseSCC0, SparseSCC0, 0x100000, 16);
  tc_slot.map_pair(this, DenseSCC1, SparseSCC1, 0x180000, 16);
  constexpr u32 scc_pclk_hz = 7372800; // Communications, printer, mouse and keyboard PCLK (EK-D3SYS-PM, §9.5.2.4).
  for (unsigned number = 0; number < scc.size(); ++number) {
    for (const auto channel : scc_channels)
      scc[number].set_tx_clock(channel, scc_pclk_hz);
    scc[number].set_transmit([this, number](Z85C30::Channel channel, u8 value) {
      if (channel == Z85C30::Channel::B) {
        if (ports[number].listener)
          ports[number].listener->write(reinterpret_cast<const char*>(&value), 1); // Communications and printer ports (EK-D3SYS-PM, Table 34).
      } else if (number == 0) {
        mouse.command(value);
        if (!mouse.streaming())
          cancel_input(InputEvent::Type::Mouse);
      } else if (keyboard.command(value))
        cancel_input(InputEvent::Type::Key);
    });
  }
  save_item(scc_dma_slot, "scc.dma_slot");
  mouse.reset();
  mouse.rebase_clock(serial_clock_ns);
  keyboard.reset();
  keyboard.rebase_clock(serial_clock_ns);
  auto& pointer = mouse.state();
  save_item(pointer.stream_wait_ns, "mouse.stream_wait_ns");
  save_item(pointer.wire_wait_ns, "mouse.wire_wait_ns");
  save_item(pointer.dx, "mouse.dx");
  save_item(pointer.dy, "mouse.dy");
  save_item(pointer.buttons, "mouse.buttons");
  save_item(pointer.buttons_changed, "mouse.buttons_changed");
  save_item(pointer.streaming, "mouse.streaming");
  save_item(pointer.testing, "mouse.testing");
  save_item(pointer.report, "mouse.report");
  save_item(pointer.position, "mouse.position");
  save_item(pointer.length, "mouse.length");
  register_scc_state(0);
  register_scc_state(1);
  register_keyboard_state();
  tc_slot.connect_irq([this] { return interrupt(); });
}

void Dec3000IOCTL::init()
{
  const char* names[] = { "onboard.scc0.b", "onboard.scc1.b" };
  for (unsigned number = 0; number < ports.size(); ++number) {
    auto* serial = myCfg->find_direct_child(names[number]);
    if (!serial || serial->get_bool_value("disabled") || serial->get_bool_value("null_attach"))
      continue;
    auto& listener = ports[number].listener;
    listener = std::make_unique<SerialListener>(number, number ? "SCC1-B" : "SCC0-B");
    listener->open(serial, number ? "onboard.scc1.b(serial)" : "onboard.scc0.b(serial)", false);
  }

  auto* ethernet = myCfg->find_direct_child("onboard.net0");
  if (!build_dec_station_rom(station_rom, {0x08, 0x00, 0x2b, 0xe5, 0x40, 0x00}, ethernet ? ethernet->get_text_value("mac") : nullptr))
    FAILURE(Configuration, "Invalid onboard.net0 Ethernet address");
  if (!ethernet)
    return;
  ethernet_backend.reset(create_network_backend("onboard.net0(lance)", ethernet));
  if (!ethernet_backend || !ethernet_backend->init("onboard.net0(lance)", ethernet))
    FAILURE(Configuration, "Could not initialize the onboard LANCE network backend");
  // Let the Am7990 apply the guest's physical and logical address filters.
  ethernet_backend->set_filter(nullptr, 0, true, false, false, false);
}

std::string Dec3000IOCTL::station_rom_identity() const
{
  std::string id = ":ESAR";
  for (unsigned octet = 0; octet < 6; ++octet)
    id += ':' + std::to_string(station_rom[octet]);
  return id;
}

void Dec3000IOCTL::register_keyboard_state()
{
  auto& k = keyboard.state();
  save_item(k.mode, "lk401.mode");
  save_item(k.buffer, "lk401.buffer");
  save_item(k.delay, "lk401.delay");
  save_item(k.rate, "lk401.rate");
  save_item(k.held, "lk401.held");
  save_item(k.held_code, "lk401.held_code");
  save_item(k.held_count, "lk401.held_count");
  save_item(k.deferred, "lk401.deferred");
  save_item(k.deferred_count, "lk401.deferred_count");
  save_item(k.fifo, "lk401.fifo");
  save_item(k.count, "lk401.count");
  save_item(k.locked_ack, "lk401.locked_ack");
  save_item(k.locked, "lk401.locked");
  save_item(k.overflow, "lk401.overflow");
  save_item(k.repeat_key, "lk401.repeat_key");
  save_item(k.repeat_enabled, "lk401.repeat_enabled");
  save_item(k.repeat_inhibit, "lk401.repeat_inhibit");
  save_item(k.last_code, "lk401.last_code");
  save_item(k.pending, "lk401.pending");
  save_item(k.pending_count, "lk401.pending_count");
  save_item(k.extended, "lk401.extended");
  save_item(k.testing, "lk401.testing");
  save_item(k.stuck, "lk401.stuck");
  save_item(k.leds, "lk401.leds");
  save_item(k.click, "lk401.click");
  save_item(k.ctrl_click, "lk401.ctrl_click");
  save_item(k.bell, "lk401.bell");
  save_item(k.repeat_wait_ns, "lk401.repeat_wait_ns");
  save_item(k.parameter_wait_ns, "lk401.parameter_wait_ns");
  save_item(k.wire_wait_ns, "lk401.wire_wait_ns");
}

void Dec3000IOCTL::register_scc_state(unsigned number)
{
  auto& chip = scc[number].state();
  save_item(chip.pointer, "scc.pointer", number);
  save_item(chip.vector, "scc.vector", number);
  save_item(chip.wr9, "scc.wr9", number);
  save_item(chip.in_service, "scc.in_service", number);
  for (int channel = 0; channel < 2; ++channel) {
    const int i = 2 * number + channel;
    auto& p = chip.channels[channel];
    save_item(p.wr, "scc.wr", i);
    save_item(p.wr7_prime, "scc.wr7_prime", i);
    save_item(p.rx, "scc.rx", i);
    save_item(p.count, "scc.count", i);
    save_item(p.rx_errors, "scc.rx_errors", i);
    save_item(p.overrun, "scc.overrun", i);
    save_item(p.rx_locked, "scc.rx_locked", i);
    save_item(p.last_rx, "scc.last_rx", i);
    save_item(p.tx, "scc.tx", i);
    save_item(p.tx_full, "scc.tx_full", i);
    save_item(p.tx_pending, "scc.tx_pending", i);
    save_item(p.tx_shift, "scc.tx_shift", i);
    save_item(p.tx_starting, "scc.tx_starting", i);
    save_item(p.tx_remaining_ns, "scc.tx_remaining_ns", i);
    save_item(p.rx_first, "scc.rx_first", i);
    save_item(p.underrun, "scc.underrun", i);
  }
}

u32 Dec3000IOCTL::read_scc(int index, u32 offset, u32 lanes)
{
  // Channel B precedes A on both SCCs; both transfer on D<15:8> (EK-D3SYS-PM, Tables 23–24 and §9.5.2.4).
  if (!(lanes & 0xff00))
    return 0;
  const auto channel = (offset & 8) ? Z85C30::Channel::A : Z85C30::Channel::B;
  auto& controller = scc[scc_number(index)];
  return u32((offset & 4) ? controller.read_data(channel) : controller.read_control(channel)) << 8;
}

void Dec3000IOCTL::write_scc(int index, u32 offset, u32 value, u32 mask)
{
  if (!(support & scc_reset_n) || !(mask & 0xff00))
    return;
  const auto channel = (offset & 8) ? Z85C30::Channel::A : Z85C30::Channel::B;
  const u8 byte = static_cast<u8>(value >> 8);
  const unsigned number = scc_number(index);
  auto& controller = scc[number];
  const bool idle = !controller.next_tx_ns(channel);
  if (offset & 4)
    controller.write_data(channel, byte);
  else
    controller.write_control(channel, byte);
  if (idle && controller.next_tx_ns(channel)) {
    schedule_tx(number, channel, cSystem->get_cpu(0)->get_icount());
    device_wakeup.notify();
  }
}

void Dec3000IOCTL::schedule_tx(unsigned number, Z85C30::Channel channel, u64 instruction)
{
  // Estimate one EV4 cycle per instruction for the first Tx bit so host stalls cannot race TxIP (UM010901, §4.2.1.1).
  const auto& controller = scc[number];
  const u64 bit_ns = controller.next_tx_ns(channel) ? controller.tx_interrupt_bit_ns(channel) : 0;
  const u64 cycles = (bit_ns * cSystem->get_cpu(0)->get_speed() + 999999999) / 1000000000;
  tx_ready_instruction[number][static_cast<unsigned>(channel)] = cycles ? instruction + cycles : 0;
}

u64 Dec3000IOCTL::tx_elapsed_ns(unsigned number, Z85C30::Channel channel, u64 elapsed) const
{
  const u64 ready = tx_ready_instruction[number][static_cast<unsigned>(channel)];
  if (!ready)
    return elapsed;
  const u64 retired = cpu_instructions.load(std::memory_order_relaxed);
  if (retired >= ready)
    return elapsed;
  const u64 remaining = scc[number].next_tx_ns(channel);
  const u64 minimum = (ready - retired) * 1000000000 / cSystem->get_cpu(0)->get_speed();
  return remaining > minimum ? (std::min)(elapsed, remaining - minimum) : 0;
}

static int isdn_dma_pointer_index(u64 offset)
{
  return offset >= 0x80 && offset <= 0xb0 && !(offset & 0xf) ? int((offset - 0x80) >> 4) : -1;
}

static int data_buffer_index(u64 offset)
{
  return offset >= 0xc0 && offset <= 0xf0 && !(offset & 0xf) ? int((offset - 0xc0) >> 4) : -1;
}

bool Dec3000IOCTL::is_common_csr(u64 offset)
{
  return offset == 0x20 || offset == 0x30 || offset == 0x40 || offset == 0x50
      || isdn_dma_pointer_index(offset) >= 0 || data_buffer_index(offset) >= 0
      || offset == 0x100 || offset == 0x110 || offset == 0x120 || offset == 0x140 || offset == 0x150
      || offset == 0x160 || offset == 0x180 || offset == 0x190;
}

u32 Dec3000IOCTL::read_csr(u32 offset) const
{
  if (const int slot = isdn_dma_pointer_index(offset); slot >= 0)
    return isdn_dma_pointers[slot];
  if (const int index = data_buffer_index(offset); index >= 0)
    return data_buffers[index];
  switch (offset) {
  case 0x20:  return lance_dma_pointer;
  case 0x30:  return dma_transmit_pointer[0];
  case 0x40:  return dma_receive_pointer[0];
  case 0x50:  return dma_transmit_pointer[1];
  case 0x60:  return dma_receive_pointer[1];
  case 0x100: return support;
  case 0x110: return io_interrupts();
  case 0x120: return interrupt_mask;
  case 0x140: return isdn_tx_data;
  case 0x150: return isdn_rx_data;
  case 0x160: return lance_io_slot;
  case 0x180: return scc_dma_slot[0];
  case 0x190: return scc_dma_slot[1];
  default:    return 0;
  }
}

void Dec3000IOCTL::write_csr(u32 offset, u32 value, u32 mask)
{
  if (offset == 0x20) {
    lance_dma_pointer = (lance_dma_pointer & ~mask) | (value & mask); // All three LDP fields are CPU-writable (EK-D3SYS-PM, §7.3.1).
  } else if (const int slot = isdn_dma_pointer_index(offset); slot >= 0) {
    auto& pointer = isdn_dma_pointers[slot];
    pointer = (pointer & ~mask) | (value & mask);
    if ((slot & 1) && mask)
      isdn_next_valid[slot / 2] = true; // A buffer write queues the next 4 KiB page (EK-D3SYS-PM, §9.5.2.9).
  } else if (const int index = data_buffer_index(offset); index >= 0) {
    auto& buffer = data_buffers[index];
    buffer = (buffer & ~mask) | (value & mask);
  } else if (offset == 0x100) {
    const u32 previous = support;
    support = (support & ~mask) | (value & mask);
    if ((previous & ~support) & lance_reset_n)
      lance.reset();
    if ((previous ^ support) & rtc_reset_n)
      rtc.set_reset(!(support & rtc_reset_n));
    if ((previous & ~support) & scc_reset_n) {
      tx_ready_instruction = {};
      for (auto& controller : scc)
        controller.reset();
    }
    if ((previous & ~support) & isdn_reset_n)
      isdn.reset();
  } else if (offset == 0x110) {
    dma_interrupts &= value | ~mask; // SIR DMA reasons clear individually on a zero write (EK-D3SYS-PM, §7.3.12).
  } else if (offset == 0x120) {
    interrupt_mask = (interrupt_mask & ~mask) | (value & mask);
  } else if (offset == 0x140 || offset == 0x150) {
    auto& data = offset == 0x140 ? isdn_tx_data : isdn_rx_data;
    data = ((data & ~mask) | (value & mask)) & 0xffffff; // Only 24 bits enter the serial shifter (EK-D3SYS-PM, §§7.3.15–16).
  } else if (offset == 0x160) {
    lance_io_slot = ((lance_io_slot & ~mask) | (value & mask)) & 0x3ff; // LANCE I/O slot select and register address (EK-D3SYS-PM, §7.3.17).
  } else if (offset == 0x180 || offset == 0x190) {
    auto& slot = scc_dma_slot[offset == 0x190];
    slot = ((slot & ~mask) | (value & mask)) & 0x3ff; // SCC DMA slot selects and register addresses (EK-D3SYS-PM, §§7.3.18–19).
  } else if (offset == 0x30 || offset == 0x40 || offset == 0x50 || offset == 0x60) {
    // POST tests the printer TX pointer even though the 300 has no printer DMA (EK-D3SYS-PM, §7.3.4; EK-PELCN-SV, Table 3-6).
    auto& pointer = (offset & 0x10) ? dma_transmit_pointer[offset >= 0x50] : dma_receive_pointer[offset >= 0x50];
    pointer = (pointer & ~mask) | (value & mask);
  }
}

u32 Dec3000IOCTL::io_interrupts() const
{
  const u32 isdn_irq = isdn.interrupt() ? 1U << 13 : 0; // SIR<13> follows the codec interrupt (EK-D3SYS-PM, §7.3.12).
  return console_strap | dma_interrupts | isdn_irq | (lance_irq ? lance_interrupt : 0)
    | (scc[0].interrupt() ? scc0_interrupt : 0) | (scc[1].interrupt() ? scc1_interrupt : 0);
}

bool Dec3000IOCTL::interrupt() const
{
  // SIMR gates the CPU interrupt without clearing the pending SIR bit (EK-D3SYS-PM, §7.3.13).
  return (interrupt_mask & io_interrupts()) != 0;
}

u64 Dec3000IOCTL::ioctl_dma_address(u32 pointer)
{
  return (u64(pointer & 31) << 29) | ((pointer >> 3) & 0x1ffffffc); // IOCTL splits PA<33:29,28:2> across its pointer (EK-D3SYS-PM, §§7.3.1–9).
}

u32 Dec3000IOCTL::ioctl_dma_pointer(u64 address)
{
  return (u32(address) << 3) | ((address >> 29) & 31);
}

std::optional<u64> Dec3000IOCTL::lance_dma_address(u32 address, unsigned burst_offset, bool write)
{
  // LDP<19:5> latches A<15:1> for each descriptor word or FIFO burst (EK-D3SYS-PM, §§7.3.1, 9.5.2.3).
  lance_dma_pointer = (lance_dma_pointer & 0xfff0001fU) | (((address - burst_offset) & 0xfffeU) << 4);
  const auto physical = tc_slot.dma_address(ioctl_dma_address(lance_dma_pointer) + burst_offset, write);
  if (!physical)
    return std::nullopt;
  return *physical & 0x3fffffffU; // Physical DMA uses PA<29:0> after any TC0 translation (EK-D3SYS-PM, §§9.2.1–2).
}

bool Dec3000IOCTL::lance_read_word(u32 address, u16& value, unsigned burst_offset)
{
  if (!(support & lance_dma_enable))
    return false;
  const auto physical = lance_dma_address(address, burst_offset, false);
  if (!physical || *physical >= cSystem->linear_ram_size()) {
    dma_interrupts |= lance_read_error;
    support &= ~lance_dma_enable;
    return false;
  }
  value = u16(cSystem->ReadMem(*physical, 16, this));
  return true;
}

bool Dec3000IOCTL::lance_write_word(u32 address, u16 value, unsigned burst_offset)
{
  if (!(support & lance_dma_enable))
    return false;
  const auto physical = lance_dma_address(address, burst_offset, true);
  if (!physical || *physical >= cSystem->linear_ram_size())
    return false;
  cSystem->WriteMem(*physical, 16, value, this);
  return true;
}

void Dec3000IOCTL::step_isdn_dma(unsigned slot)
{
  const u32 enable = slot == 0 ? isdn_tx_enable : isdn_rx_enable;
  if (!(support & enable)) return;
  u32& pointer = isdn_dma_pointers[slot];
  const u64 address = ioctl_dma_address(pointer);
  auto physical = tc_slot.dma_address(address, slot != 0);
  if (physical)
    *physical &= 0x3fffffffU; // Physical TURBOchannel DMA uses PA<29:0> after TC0 translation (EK-D3SYS-PM, §§9.2.1–2).
  if (!physical || *physical >= cSystem->linear_ram_size()) {
    dma_interrupts |= isdn_overrun;
    support &= ~enable;
    return;
  }
  if (!slot)
    isdn_tx_data = u32(cSystem->ReadMem(*physical, 32, this)) & 0xffffff;
  else
    cSystem->WriteMem(*physical, 32, isdn_rx_data, this);
  pointer = ioctl_dma_pointer(address + 4);
  if (!((address + 4) & 0xfff)) {
    // A 4 KiB crossing consumes the queued pointer or disables the exhausted channel (EK-D3SYS-PM, §9.5.2.9).
    pointer = isdn_dma_pointers[slot + 1];
    dma_interrupts |= slot == 0 ? isdn_tx_loaded : isdn_rx_loaded;
    if (!std::exchange(isdn_next_valid[slot / 2], false)) {
      support &= ~enable;
      dma_interrupts |= isdn_overrun;
    }
  }
}

void Dec3000IOCTL::advance_isdn(u64 elapsed_ns)
{
  while (const u32 remaining = isdn.next_frame_ns()) {
    const bool dma = (support & (isdn_rx_enable | isdn_tx_enable)) != 0;
    const u64 step = dma ? std::min<u64>(elapsed_ns, remaining) : elapsed_ns;
    const u32 previous_shift = isdn_rx_shift;
    if (isdn.advance(step, isdn_tx_data, isdn_rx_shift)) {
      isdn_rx_data = step - remaining >= Am79C30A::frame_ns ? isdn_rx_shift : previous_shift; // SFS latches the previous frame (§9.5.2.8).
      step_isdn_dma(0);
      step_isdn_dma(2);
    }
    elapsed_ns -= step;
    if (!elapsed_ns) break;
  }
}

void Dec3000IOCTL::service_scc_dma()
{
  if (support & comm_dma_enable)
    service_scc_dma(0);
  if (support & printer_dma_enable)
    service_scc_dma(1);
}

void Dec3000IOCTL::service_scc_dma(unsigned number)
{
  if (!(support & scc_reset_n) || scc_dma_slot[number] != (number ? 0x16 : 0x14))
    return; // Select 4 or 6, address 1 selects the corresponding B data register (EK-D3SYS-PM, §§7.3.18–19).
  // SSR<29:28> and SIR<27:24> mirror the communications DMA controls for the printer (EK-D3SYS-PM, §§7.3.11–12).
  const u32 enables = support >> (number ? 28 : 30);
  const unsigned shift = number ? 4 : 0;
  auto& tx_pointer = dma_transmit_pointer[number];
  auto& rx_pointer = dma_receive_pointer[number];
  auto& controller = scc[number];
  const auto channel = Z85C30::Channel::B;
  for (;;) {
    if ((enables & 1) && !(dma_interrupts & (receive_overrun >> shift)) && controller.receive_dma_request(channel)) {
      const u64 address = ioctl_dma_address(rx_pointer);
      const auto physical = tc_slot.dma_address(address, true);
      if (!physical)
        return;
      if (*physical < cSystem->linear_ram_size()) {
        cSystem->WriteMem(*physical, 32, u32(controller.read_data(channel)) << 8, this);
        rx_pointer = ioctl_dma_pointer(address + 4);
        if (((address + 4) & 0x7ff) == 0)
          dma_interrupts |= receive_half_page >> shift; // The half-page notice is latched at both 2 KiB boundaries (EK-D3SYS-PM, §7.3.12).
        if (((address + 4) & 0xfff) == 0)
          dma_interrupts |= receive_overrun >> shift;
        continue;
      }
    }
    if (!(enables & 2) || (dma_interrupts & ((transmit_page_end | transmit_read_error) >> shift))
        || !controller.transmit_dma_request(channel))
      return;
    const u64 address = ioctl_dma_address(tx_pointer);
    const auto physical = tc_slot.dma_address(address, false);
    if (!physical || *physical >= cSystem->linear_ram_size()) {
      dma_interrupts |= transmit_read_error >> shift;
      return;
    }
    controller.write_data(channel, u8(cSystem->ReadMem(*physical, 32, this) >> 8)); // Only byte lane 1 feeds the SCC transmitter (EK-D3SYS-PM, §9.5.2.5).
    tx_pointer = ioctl_dma_pointer(address + 4);
    if (((address + 4) & 0xfff) == 0)
      dma_interrupts |= transmit_page_end >> shift;
  }
}

void Dec3000IOCTL::register_clock(const char* default_path, int dense, int sparse)
{
  // One byte per longword, including 50 bytes of NVR (EK-D3SYS-PM, §7.7, §9.5.2.7).
  tc_slot.map_pair(this, dense, sparse, 0x200000, sizeof(rtc.state.regs) * 4);
  rtc.load_battery(myCfg->get_text_value("rom.toy", default_path));
  rtc.set_reset(true);
  save_item(rtc.state.regs, "rtc.regs");
  save_item(rtc.state.visible, "rtc.visible");
  save_item(rtc.state.phase_ns, "rtc.phase_ns");
  save_item(rtc.state.fall_back, "rtc.fall_back");
  save_item(rtc.state.reset_held, "rtc.reset_held");
}

void Dec3000IOCTL::run_devices()
{
  auto next_poll = std::chrono::steady_clock::now();
  std::unique_lock<std::recursive_mutex> lock(cSystem->get_device_bus_mutex());
  while (device_sample != std::chrono::steady_clock::time_point{}) {
    if ((ports[0].listener || ports[1].listener) && std::chrono::steady_clock::now() >= next_poll) {
      next_poll = std::chrono::steady_clock::now() + std::chrono::milliseconds(10);
      lock.unlock();
      try {
        for (auto& port : ports) {
          if (!port.listener)
            continue;
          if (!port.listener->service_connection())
            port.pos = port.size = 0;
          else if (port.pos == port.size) {
            port.pos = 0;
            port.size = port.listener->read_input(port.input);
          }
        }
      } catch (...) {
        lock.lock();
        listener_error = std::current_exception();
        return;
      }
      lock.lock();
      if (device_sample == std::chrono::steady_clock::time_point{})
        break;
    }
    for (unsigned number = 0; number < ports.size(); ++number) {
      auto& port = ports[number];
      if (port.pos < port.size && (support & scc_reset_n) && scc[number].can_receive(Z85C30::Channel::B)) {
        scc[number].receive(Z85C30::Channel::B, port.input[port.pos++]);
        service_scc_dma(number);
      }
    }
    refresh_devices();
    tc_slot.irq_changed();
    update_clock_irq();
    const u64 next_clock = rtc.next_irq_ns();
    u64 wait_ns = next_clock ? std::min<u64>(next_clock, LK401::frame_ns) : LK401::frame_ns;
    if (const u32 next_poll = next_lance_poll_ns())
      wait_ns = std::min<u64>(wait_ns, next_poll);
    if (const u32 next_frame = isdn.next_frame_ns())
      wait_ns = std::min<u64>(wait_ns, next_frame);
    for (const auto& controller : scc) {
      for (const auto channel : scc_channels)
        if (const u64 next_tx = controller.next_tx_ns(channel))
          wait_ns = std::min<u64>(wait_ns, next_tx);
    }
    const auto deadline = device_sample + std::chrono::nanoseconds(wait_ns); // TOY IRQ1 can recur every 976.5625 µs (EK-D3SYS-PM, §§9.5.2.7, 17.5).
    const auto observed = device_wakeup.generation();
    lock.unlock();
    device_wakeup.wait_until(observed, deadline, std::chrono::microseconds(LK401::frame_ns / 1000));
    lock.lock();
  }
}

Dec3000IOCTL::InputResult Dec3000IOCTL::queue_input(const InputEvent* events, size_t count,
    u64* batch_id, const unsigned* expected_buttons, size_t source)
{
  if (source >= INPUT_SOURCES || (count && !events)) return InputResult::Invalid;
  if (count > INPUT_CAPACITY) return InputResult::Full;
  bool has_mouse = false;
  for (size_t index = 0; index < count; ++index) {
    const auto& event = events[index];
    if (event.type == InputEvent::Type::Key) {
      if (!LK401::valid_key(event.key)) return InputResult::Invalid;
    } else if (event.type == InputEvent::Type::Mouse) {
      if (event.buttons > 7 || event.dz || event.dx < -32767 || event.dx > 32767 ||
          event.dy < -32767 || event.dy > 32767) return InputResult::Invalid;
      has_mouse = true;
    } else return InputResult::Invalid;
  }

  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  if (device_sample == std::chrono::steady_clock::time_point{}) return InputResult::Unavailable;
  if (has_mouse && (!mouse.streaming() || (expected_buttons && *expected_buttons != input_buttons(source))))
    return InputResult::Unavailable;
  if (count > INPUT_CAPACITY - input_queue.size()) return InputResult::Full;
  const size_t tag = batch_id ? begin_batch(count, *batch_id) : 0;
  if (batch_id && !tag) return InputResult::Full;
  for (size_t index = 0; index < count; ++index)
    input_queue.push_back({events[index], source, tag});
  device_wakeup.notify();
  return InputResult::Accepted;
}

bool Dec3000IOCTL::input_status(u64 id, InputStatus& status)
{
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  return lookup_batch(id, status);
}

unsigned Dec3000IOCTL::input_buttons(size_t source)
{
  if (source >= INPUT_SOURCES) return 0;
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  for (auto it = input_queue.rbegin(); it != input_queue.rend(); ++it)
    if (it->source == source && it->event.type == InputEvent::Type::Mouse)
      return it->event.buttons;
  return mouse.input_buttons(source);
}

void Dec3000IOCTL::cancel_input(InputEvent::Type type, size_t source)
{
  input_queue.erase(std::remove_if(input_queue.begin(), input_queue.end(), [&](const QueuedEvent& item) {
    if (item.event.type != type || (source != INPUT_SOURCES && item.source != source)) return false;
    finish_batch_event(item.tag, true);
    return true;
  }), input_queue.end());
  if (type == InputEvent::Type::Mouse) {
    if (source == INPUT_SOURCES) {
      for (size_t client = 0; client < INPUT_SOURCES; ++client)
        mouse.release_input(client);
    } else mouse.release_input(source);
  }
}

void Dec3000IOCTL::release_input(size_t source)
{
  if (source >= INPUT_SOURCES) return;
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  cancel_input(InputEvent::Type::Key, source);
  cancel_input(InputEvent::Type::Mouse, source);
  keyboard.release_input(source);
}

void Dec3000IOCTL::service_input()
{
  while (!input_queue.empty() && !mouse.reporting()) {
    auto& item = input_queue.front();
    bool cancelled = false;
    if (item.event.type == InputEvent::Type::Key) {
      if (!keyboard.can_inject()) return;
      cancelled = !keyboard.inject_key(item.event.key, item.source);
    } else if (keyboard.state().count || !mouse.inject_motion(item.event, item.source)) {
      return;
    }
    finish_batch_event(item.tag, cancelled);
    input_queue.pop_front();
  }
}

void Dec3000IOCTL::start_threads()
{
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  if (!device_thread.joinable()) {
    device_sample = cSystem->device_access_time();
    device_thread = CThread::start_worker(&Dec3000IOCTL::run_devices, this);
  }
}

void Dec3000IOCTL::stop_threads()
{
  {
    std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
    if (device_sample != std::chrono::steady_clock::time_point{}) {
      for (size_t source = 0; source < INPUT_SOURCES; ++source)
        release_input(source);
      refresh_devices();
      tc_slot.irq_changed();
      device_sample = {};
      update_clock_irq();
      device_wakeup.notify();
    }
  }
  if (device_thread.joinable())
    device_thread.join();
}

void Dec3000IOCTL::check_state()
{
  {
    std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
    if (listener_error)
      std::rethrow_exception(listener_error);
  }
  for (auto& port : ports)
    if (port.listener)
      port.listener->check_break(*cSystem);
  flush_storage();
}

u32 Dec3000IOCTL::next_lance_poll_ns() const
{
  const bool active = lance.transmitter_on() || (ethernet_backend && lance.receiver_on());
  return active ? Am7990::poll_interval_ns - lance_poll_phase_ns : 0;
}

void Dec3000IOCTL::advance_lance(u64 elapsed_ns)
{
  const u32 remaining = next_lance_poll_ns();
  if (!remaining)
    return;
  if (elapsed_ns < remaining) {
    lance_poll_phase_ns += u32(elapsed_ns);
    return;
  }
  lance_poll_phase_ns = u32((elapsed_ns - remaining) % Am7990::poll_interval_ns);
  lance.poll();
  if (ethernet_backend) {
    for (unsigned count = 0; count < 64; ++count) {
      const u8* frame;
      int length;
      if (ethernet_backend->receive(&frame, &length) != 1) break;
      if (length > 0 && lance.receive(frame, size_t(length)))
        ethernet_backend->record_activity();
    }
  }
  tc_slot.irq_changed();
}

void Dec3000IOCTL::refresh_devices()
{
  if (device_sample == std::chrono::steady_clock::time_point{})
    return;
  const auto now = cSystem->device_access_time();
  u64 elapsed = 0;
  if (now > device_sample) {
    elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - device_sample).count();
    rtc.advance(elapsed);
    serial_clock_ns += elapsed;
    device_sample = now;
  }
  if (elapsed) {
    for (unsigned number = 0; number < scc.size(); ++number) {
      for (const auto channel : scc_channels) {
        if (!scc[number].advance_tx(channel, tx_elapsed_ns(number, channel, elapsed)))
          continue;
        schedule_tx(number, channel, cpu_instructions.load(std::memory_order_relaxed));
        if (channel == Z85C30::Channel::B)
          service_scc_dma(number);
        tc_slot.irq_changed();
      }
    }
    const bool codec_irq = isdn.interrupt();
    const u32 previous_dma = dma_interrupts;
    advance_isdn(elapsed);
    if (isdn.interrupt() != codec_irq || dma_interrupts != previous_dma)
      tc_slot.irq_changed();
    advance_lance(elapsed);
  }
  u8 byte;
  while (mouse.next_byte(byte, serial_clock_ns))
    scc[0].receive(Z85C30::Channel::A, byte);
  while (keyboard.next_byte(byte, serial_clock_ns))
    scc[1].receive(Z85C30::Channel::A, byte);
  service_input();
}

s64 Dec3000IOCTL::clock_deadline_ns() const
{
  if (device_sample == std::chrono::steady_clock::time_point{})
    return 0;
  if (rtc.interrupt())
    return -1;
  const u64 remaining = rtc.next_irq_ns();
  return remaining ? std::chrono::duration_cast<std::chrono::nanoseconds>(device_sample.time_since_epoch()).count() + s64(remaining) : 0;
}

void Dec3000IOCTL::update_clock_irq(bool force)
{
  deadline_ns.store(clock_deadline_ns(), std::memory_order_relaxed);
  const bool level = rtc.interrupt();
  if (cSystem->get_cpu_num() && (force || level != clock_irq_asserted)) {
    clock_irq_asserted = level;
    cSystem->get_cpu(0)->irq_h(1, level, 0); // The TOY drives IRQ1 directly (EK-D3SYS-PM, §17.5).
  }
}

int Dec3000IOCTL::service_clock(std::chrono::steady_clock::time_point now, int budget)
{
  cpu_instructions.store(cSystem->get_cpu(0)->get_icount(), std::memory_order_relaxed);
  const s64 due = deadline_ns.load(std::memory_order_relaxed);
  if (!due)
    return budget;
  if (due > 0) {
    const auto remaining = std::chrono::nanoseconds(due) - now.time_since_epoch();
    if (remaining >= std::chrono::milliseconds(1))
      return budget;
    if (remaining <= std::chrono::nanoseconds::zero()) {
      std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
      refresh_devices();
      update_clock_irq();
    }
  }
  // Keep dispatches short near an RTC edge and across the register C acknowledgement (EK-D3SYS-PM, §17.5).
  return (std::min)(budget, 64);
}

void Dec3000IOCTL::flush_storage()
{
  DS1287A::BatteryImage image;
  {
    std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
    refresh_devices();
    if (!rtc.take_battery_image(image))
      return;
  }
  try {
    rtc.save_battery(image);
  } catch (...) {
    std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
    rtc.mark_battery_dirty();
    throw;
  }
}

void Dec3000IOCTL::ResetPCI()
{
  tx_ready_instruction = {};
  support = interrupt_mask = dma_interrupts = 0;
  lance_dma_pointer = lance_io_slot = 0;
  lance_poll_phase_ns = 0;
  lance.reset();
  dma_transmit_pointer[0] = dma_transmit_pointer[1] = 0;
  dma_receive_pointer[0] = dma_receive_pointer[1] = 0;
  isdn_next_valid[0] = isdn_next_valid[1] = false;
  isdn_tx_data = isdn_rx_data = isdn_rx_shift = 0;
  isdn.reset();
  for (auto& pointer : isdn_dma_pointers)
    pointer = 0;
  for (auto& buffer : data_buffers)
    buffer = 0;
  scc_dma_slot[0] = scc_dma_slot[1] = 0;
  rtc.set_reset(true);
  for (auto& controller : scc)
    controller.reset();
  cancel_input(InputEvent::Type::Key);
  cancel_input(InputEvent::Type::Mouse);
  mouse.reset();
  mouse.rebase_clock(serial_clock_ns);
  keyboard.reset();
  keyboard.rebase_clock(serial_clock_ns);
  tc_slot.irq_changed();
  update_clock_irq();
}

void Dec3000IOCTL::prepare_snapshot()
{
  mouse.prepare_snapshot();
  keyboard.prepare_snapshot();
}

int Dec3000IOCTL::RestoreState(FILE* file)
{
  if (CSystemComponent::RestoreState(file))
    return -1;
  if ((lance_io_slot & ~0x3ffU) || lance.state.rap > 3 || lance_poll_phase_ns >= Am7990::poll_interval_ns)
    return -1;
  if (!isdn.valid_state() || ((isdn_tx_data | isdn_rx_data | isdn_rx_shift) & 0xff000000U))
    return -1;
  if (((scc_dma_slot[0] | scc_dma_slot[1]) & ~0x3ffU) || !scc[0].valid_state() || !scc[1].valid_state() ||
      !mouse.valid_state() || !keyboard.valid_state())
    return -1;
  return rtc.valid_state() && rtc.state.reset_held == !(support & rtc_reset_n) ? 0 : -1;
}

void Dec3000IOCTL::finalize_restore() noexcept
{
  tx_ready_instruction = {};
  lance.sync_irq();
  rtc.mark_battery_dirty();
  cancel_input(InputEvent::Type::Key);
  cancel_input(InputEvent::Type::Mouse);
  mouse.rebase_clock(serial_clock_ns);
  keyboard.rebase_clock(serial_clock_ns);
  update_clock_irq(true);
}
