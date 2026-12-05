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

#include "StdAfx.h"
#include "system/PelicanIOCTL.h"
#include "system/System_pelican.h"
#include "network/NetworkBackend.h"
#include <utility>

enum PelicanIOCTLRange { DenseROM, SparseROM, DenseCSR, SparseCSR, DenseSCC0, SparseSCC0, DenseSCC1, SparseSCC1, DenseTOY, SparseTOY, DenseESAR, SparseESAR, DenseLANCE, SparseLANCE, DenseISDN, SparseISDN };
static constexpr u32 isdn_reset_n = 1U << 12; // SSR<12> releases the ISDN/audio chip from reset (EK-D3SYS-PM, §7.3.11).
static constexpr u32 isdn_rx_enable = 1U << 19, isdn_tx_enable = 1U << 20;
static constexpr u32 isdn_overrun = 1U << 20, isdn_rx_loaded = 1U << 21, isdn_tx_loaded = 1U << 22;
static constexpr u32 lance_reset_n = 1U << 8; // SSR<8> releases the LANCE from hard reset (EK-D3SYS-PM, §7.3.11).
static constexpr u32 rtc_reset_n = 1U << 10; // SSR<10> releases the RTC from reset (EK-D3SYS-PM, §7.3.11).
static constexpr u32 scc_reset_n = 1U << 11; // SSR<11> releases both SCCs from reset (EK-D3SYS-PM, §7.3.11).
static constexpr u32 lance_dma_enable = 1U << 16, lance_read_error = 1U << 16; // SSR enable and SIR read error (EK-D3SYS-PM, §§7.3.11–12).
static constexpr u32 receive_dma_enable = 1U << 30, transmit_dma_enable = 1U << 31;
static constexpr u32 support_mask = 0x0f0002bf | lance_reset_n | rtc_reset_n | scc_reset_n | isdn_reset_n | lance_dma_enable | isdn_rx_enable | isdn_tx_enable | receive_dma_enable | transmit_dma_enable; // ROM controls, read mask, device resets, Ethernet/ISDN/serial DMA and system-OK LED (§7.3.11).
static constexpr u32 scc0_interrupt = 1U << 6; // SIR<6> and SIR<7> are the SCC0 and SCC1 interrupt pins (EK-D3SYS-PM, §7.3.12).
static constexpr u32 scc1_interrupt = 1U << 7;
static constexpr u32 lance_interrupt = 1U << 8; // SIR<8> follows the Ethernet interrupt pin (EK-D3SYS-PM, §7.3.12).
static constexpr u32 receive_overrun = 1U << 28, receive_half_page = 1U << 29;
static constexpr u32 transmit_read_error = 1U << 30, transmit_page_end = 1U << 31;

static bool is_sparse(int index)
{
  return index == SparseROM || index == SparseCSR || index == SparseSCC0 || index == SparseSCC1 || index == SparseTOY || index == SparseESAR || index == SparseLANCE || index == SparseISDN;
}

static bool is_scc(int index)
{
  return index == DenseSCC0 || index == SparseSCC0 || index == DenseSCC1 || index == SparseSCC1;
}

static unsigned scc_number(int index)
{
  return (index == DenseSCC1 || index == SparseSCC1) ? 1 : 0;
}

static int isdn_dma_pointer_index(u64 offset)
{
  return offset >= 0x80 && offset <= 0xb0 && !(offset & 0xf) ? int((offset - 0x80) >> 4) : -1;
}

PelicanIOCTL::PelicanIOCTL(CConfigurator* cfg, Pelican* system) : CSystemComponent(cfg, system), board(*system),
  lance([this](u32 addr, u16& word, unsigned offset) { return lance_read_word(addr, word, offset); },
        [this](u32 addr, u16 word, unsigned offset) { return lance_write_word(addr, word, offset); },
        [this](bool asserted) { lance_irq = asserted; },
        [this](const u8* frame, size_t length) { if (ethernet_backend) ethernet_backend->send(frame, int(length)); })
{
  unsigned fitted = 0;
  const char* console = cfg->get_text_value("jumper.w2", "graphics");
  // W2 selects graphics (1–2), comm (2–3), or the SROM mini-console (3–4) via SIR<15:14> (EK-D3SYS-PM, Table 3, §7.3.12).
  if (!strcasecmp(console, "serial"))
    console_strap = 1U << 15;
  else if (!strcasecmp(console, "srom"))
    console_strap = 1U << 14;
  else if (strcasecmp(console, "graphics"))
    FAILURE(Configuration, "Pelican jumper.w2 must be graphics, serial or srom");
  for (size_t bank = 0; bank < chips.size(); ++bank) {
    const std::string key = "rom.flash" + std::to_string(bank);
    const char* path = cfg->get_text_value(key.c_str(), "");
    if (!*path)
      continue;
    if (++fitted > 3)
      FAILURE(Configuration, "The DEC 3000-300 Pelican supports at most three 256 KiB flash devices");
    chips[bank].emplace(path);
  }

  // Slot 5 maps each dense longword to an even sparse longword (EK-D3SYS-PM, Table 16 and App. A.1).
  system->RegisterMemory(this, DenseROM, U64(0x1a0000000), Intel28F020::capacity);
  system->RegisterMemory(this, SparseROM, U64(0x1b0000000), Intel28F020::capacity * 2);
  system->RegisterMemory(this, DenseCSR, U64(0x1a0040000), 0x194);
  system->RegisterMemory(this, SparseCSR, U64(0x1b0080000), 0x328);
  system->RegisterMemory(this, DenseESAR, U64(0x1a0080000), station_rom.size() * 4);
  system->RegisterMemory(this, SparseESAR, U64(0x1b0100000), station_rom.size() * 8);
  // RDP and RAP occupy adjacent dense longwords (EK-D3SYS-PM, §7.5, Table 22).
  system->RegisterMemory(this, DenseLANCE, U64(0x1a00c0000), 8);
  system->RegisterMemory(this, SparseLANCE, U64(0x1b0180000), 16);
  system->RegisterMemory(this, DenseSCC0, U64(0x1a0100000), 16);
  system->RegisterMemory(this, SparseSCC0, U64(0x1b0200000), 32);
  system->RegisterMemory(this, DenseSCC1, U64(0x1a0180000), 16);
  system->RegisterMemory(this, SparseSCC1, U64(0x1b0300000), 32);
  system->RegisterMemory(this, DenseTOY, U64(0x1a0200000), 64 * 4);
  system->RegisterMemory(this, SparseTOY, U64(0x1b0400000), 64 * 8);
  system->RegisterMemory(this, DenseISDN, U64(0x1a0240000), 8 * 4); // Eight direct registers (EK-D3SYS-PM, Table 27).
  system->RegisterMemory(this, SparseISDN, U64(0x1b0480000), 8 * 8);
  rtc.load_battery(cfg->get_text_value("rom.toy", "pelican-toy.rom"));
  rtc.set_reset(true);
  scc[0].set_transmit([this](Z85C30::Channel channel, u8 value) {
    if (channel == Z85C30::Channel::A)
      mouse.command(value);
    else if (serial_listener)
      serial_listener->write(reinterpret_cast<const char*>(&value), 1); // External communications port: SCC0-B (EK-D3SYS-PM, Table 34).
  });
  scc[1].set_transmit([this](Z85C30::Channel channel, u8 value) {
    if (channel == Z85C30::Channel::A)
      keyboard.command(value);
  });
  save_item(support, "ssr");
  save_item(interrupt_mask, "simr");
  save_item(dma_transmit_pointer, "scc.dma_tx_pointer");
  save_item(dma_receive_pointer, "scc.dma_rx_pointer");
  save_item(printer_transmit_pointer, "printer.dma_tx_pointer");
  save_item(isdn_dma_pointers, "isdn.dma_pointers");
  save_item(isdn_next_valid, "isdn.next_valid");
  save_item(isdn_tx_data, "isdn.tx_data");
  save_item(isdn_rx_data, "isdn.rx_data");
  save_item(isdn_rx_shift, "isdn.rx_shift");
  register_isdn_state();
  save_item(dma_interrupts, "scc.dma_interrupts");
  save_item(lance_io_slot, "lance.io_slot");
  save_item(lance_dma_pointer, "lance.dma_pointer");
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
  register_clock_state();
}

void PelicanIOCTL::register_isdn_state()
{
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

void PelicanIOCTL::register_clock_state()
{
  save_item(rtc.state.regs, "rtc.regs");
  save_item(rtc.state.visible, "rtc.visible");
  save_item(rtc.state.phase_ns, "rtc.phase_ns");
  save_item(rtc.state.fall_back, "rtc.fall_back");
  save_item(rtc.state.reset_held, "rtc.reset_held");
}

void PelicanIOCTL::register_keyboard_state()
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

void PelicanIOCTL::register_scc_state(unsigned number)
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
    save_item(p.rx_first, "scc.rx_first", i);
    save_item(p.underrun, "scc.underrun", i);
  }
}

void PelicanIOCTL::init()
{
  auto* serial = myCfg->find_direct_child("onboard.scc0.b");
  if (serial && !serial->get_bool_value("disabled") && !serial->get_bool_value("null_attach")) {
    serial_listener = std::make_unique<SerialListener>(0, "SCC0-B");
    serial_listener->open(serial, "onboard.scc0.b(serial)", false);
  }
  auto* ethernet = myCfg->find_direct_child("onboard.net0");
  if (!build_dec_station_rom(station_rom, {0x08, 0x00, 0x2b, 0xe5, 0x40, 0x00}, ethernet ? ethernet->get_text_value("mac") : nullptr))
    FAILURE(Configuration, "Invalid Pelican Ethernet address");
  if (!ethernet)
    return;
  const char* type = ethernet->get_text_value("type", ethernet->get_text_value("adapter") ? "pcap" : "null");
  if (!strcasecmp(type, "null") || !strcasecmp(type, "none"))
    return;
#if defined(HAVE_PCAP) || defined(HAVE_TAP_NET) || defined(HAVE_VMNET) || defined(HAVE_SLIRP)
  ethernet_backend.reset(create_network_backend("onboard.net0(lance)", ethernet));
  if (!ethernet_backend || !ethernet_backend->init("onboard.net0(lance)", ethernet))
    FAILURE(Configuration, "Could not initialize the Pelican LANCE network backend");
#else
  FAILURE(Configuration, "No host network backend is available for the Pelican LANCE in this build");
#endif
}

PelicanIOCTL::~PelicanIOCTL()
{
  stop_threads();
  try {
    flush_storage();
  } catch (const CException& error) {
    printf("%%RTC-F-NOSAVE: %s\n", error.displayText().c_str());
  }
}

std::string PelicanIOCTL::snapshot_identity() const
{
  std::string id = CSystemComponent::snapshot_identity() + ":LK401:DS1287A:SCC0-DMA";
  if (console_strap)
    id += ":W2:" + std::to_string(console_strap);
  id += ":ESAR";
  for (unsigned octet = 0; octet < 6; ++octet)
    id += ':' + std::to_string(station_rom[octet]);
  for (const auto& chip : chips) {
    id += ':';
    if (chip)
      id += std::to_string(chip->image_hash());
  }
  return id;
}

static u32 flash_longword(const u8* p)
{
  return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}

void PelicanIOCTL::load_firmware(char* system_ram, char* io_ram) const
{
  constexpr size_t header = 0x40;
  auto body_length = [&](unsigned bank, const char* module, const char* object, u32 edit) {
    const u8* image = chips[bank] ? chips[bank]->bytes().data() : nullptr;
    // The V7 payload follows the packed TURBOchannel and ROM object headers (EK-D3SYS-PM, §13.3).
    if (!image || flash_longword(&image[4]) != 0xffaa0055 ||
        memcmp(&image[8], "V7.0    DEC     ", 16) || memcmp(&image[0x18], module, 8) ||
        memcmp(&image[0x20], "ALPH", 4) || (image[0x29] & 0xf) != 1 || image[0x2b] == 0 ||
        memcmp(&image[0x30], object, 12) || flash_longword(&image[0x3c]) != edit)
      FAILURE_2(Configuration, "Pelican direct SRM requires V7.0 %s for EV4 pass 3 in rom.flash%u", module, bank);
    const size_t length = flash_longword(&image[0x2c]);
    if (length == 0 || (length & 3) || length > Intel28F020::capacity - header - 1)
      FAILURE_1(Configuration, "Invalid Pelican ROM object length in rom.flash%u", bank);
    // DEC's 3000-300 V7.0 updater stores the rotate-and-add checksum in the last chip byte (EK-D3SYS-PM, §13.3).
    u8 checksum = 0;
    for (size_t i = 0; i < header + length; ++i)
      checksum = static_cast<u8>(((checksum << 1) | (checksum >> 7)) + image[i]);
    if (checksum != image[Intel28F020::capacity - 1])
      FAILURE_1(Configuration, "Invalid Pelican firmware checksum in rom.flash%u", bank);
    return length;
  };

  const size_t sys_length = body_length(2, "PELI_SYS", "SYSTEM_ROM  ", 0x889);
  const size_t io_length = body_length(0, "PELI_IO ", "IO_ROM      ", 0x21f);
  // The SROM clears low memory before loading the two flash objects (EK-D3SYS-PM, §14.1, Table 46).
  memset(system_ram + sys_length, 0, Intel28F020::capacity - sys_length);
  memset(io_ram + io_length, 0, Intel28F020::capacity - io_length);
  memcpy(system_ram, chips[2]->bytes().data() + header, sys_length);
  memcpy(io_ram, chips[0]->bytes().data() + header, io_length);
}

unsigned PelicanIOCTL::selected_bank() const noexcept
{
  return ((support >> 8) & 2) | ((support >> 7) & 1);
}

bool PelicanIOCTL::decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept
{
  if (dsize != 32 && dsize != 64)
    return false;
  const bool sparse = is_sparse(index);
  if (address & ((sparse || dsize == 64) ? 7 : 3))
    return false;
  if (index == DenseESAR || index == SparseESAR)
    return !write && address < station_rom.size() * (sparse ? 8 : 4);
  if (index == DenseLANCE || index == SparseLANCE)
    return (support & lance_reset_n) && lance_io_slot == 3; // Slot 3, hardware address zero (EK-D3SYS-PM, §7.3.17).
  if (index == DenseISDN || index == SparseISDN)
    return true;
  if (index == DenseCSR || index == SparseCSR) {
    const u64 offset = sparse ? address >> 1 : address;
    return offset == 0x20 || offset == 0x30 || offset == 0x40 || offset == 0x50 || offset == 0x100 || offset == 0x110
        || offset == 0x120 || offset == 0x140 || offset == 0x150 || offset == 0x160 || offset == 0x180 || offset == 0x190 || isdn_dma_pointer_index(offset) >= 0;
  }
  if (is_scc(index))
    return (sparse ? address >> 1 : address) < 16;
  if (index == DenseTOY || index == SparseTOY)
    return (sparse ? address >> 1 : address) < 64 * 4;
  return chips[selected_bank()].has_value();
}

static u32 enabled_bytes(u32 enables)
{
  u32 result = 0;
  for (unsigned lane = 0; lane < 4; ++lane)
    if (enables & (1U << lane))
      result |= 0xffU << (lane * 8);
  return result;
}

u32 PelicanIOCTL::read_register(int index, u32 offset, u32 lanes)
{
  if (index == DenseROM || index == SparseROM)
    return chips[selected_bank()]->read_word(offset, support);
  if (index == DenseESAR || index == SparseESAR)
    return station_rom[offset >> 2]; // Each ESAR octet drives D<7:0> of one longword (EK-D3SYS-PM, §7.4, Table 20).
  if (index == DenseLANCE || index == SparseLANCE)
    return offset ? lance.read_rap() : lance.read_rdp();
  if (index == DenseISDN || index == SparseISDN)
    return (support & isdn_reset_n) && (lanes & 0xff00) ? u32(isdn.read(offset >> 2)) << 8 : 0; // Codec PIO uses byte 1 (EK-D3SYS-PM, §9.5.2.8).
  if (index == DenseCSR || index == SparseCSR) {
    if (const int slot = isdn_dma_pointer_index(offset); slot >= 0)
      return isdn_dma_pointers[slot];
    switch (offset) {
    case 0x20:  return lance_dma_pointer;
    case 0x30:  return dma_transmit_pointer;
    case 0x40:  return dma_receive_pointer;
    case 0x50:  return printer_transmit_pointer;
    case 0x100: return support;
    case 0x110: return io_interrupts();
    case 0x120: return interrupt_mask;
    case 0x140: return isdn_tx_data;
    case 0x150: return isdn_rx_data;
    case 0x160: return lance_io_slot;
    case 0x180: return scc_dma_slot[0];
    case 0x190: return scc_dma_slot[1];
    default:   return 0xffffffffU;
    }
  }
  if (index == DenseTOY || index == SparseTOY)
    return (lanes & 0xff) ? rtc.read(offset >> 2) : 0; // TOY registers use D<7:0> (EK-D3SYS-PM, §9.5.2.7).
  // Channel B precedes A on both SCCs; both transfer on D<15:8> (EK-D3SYS-PM, Table 23 and §9.5.2.4).
  if (!(lanes & 0xff00))
    return 0;
  const auto channel = (offset & 8) ? Z85C30::Channel::A : Z85C30::Channel::B;
  auto& controller = scc[scc_number(index)];
  return u32((offset & 4) ? controller.read_data(channel) : controller.read_control(channel)) << 8;
}

u64 PelicanIOCTL::ReadMem(int index, u64 address, int dsize)
{
  const bool sparse = is_sparse(index);
  const u32 offset = static_cast<u32>(sparse ? address >> 1 : address);
  // Set bits suppress their sparse read lanes (EK-D3SYS-PM, §7.3.11).
  const u32 lanes = sparse && (support & 0x10) ? ~enabled_bytes(support) : 0xffffffffU;
  const bool serial = is_scc(index);
  const bool clock = index == DenseTOY || index == SparseTOY;
  const bool network = index == DenseLANCE || index == SparseLANCE;
  const bool sir = (index == DenseCSR || index == SparseCSR) && offset == 0x110;
  const bool codec = index == DenseISDN || index == SparseISDN;
  if (serial || clock || network || sir || codec)
    refresh_devices();
  const u32 low = read_register(index, offset, lanes) & lanes;
  u64 value = low;
  if (dsize == 64) {
    // Dense LDQ reads two longwords; sparse LDQ duplicates one (EK-D3SYS-PM, Tables 75–76).
    const u32 high = sparse ? low : read_register(index, offset + 4, lanes);
    value |= u64(high) << 32;
  }
  if (serial || codec)
    board.update_io_irq();
  if (clock) {
    board.update_clock_irq();
    if (offset == 0x30) // Reading register C acknowledges the clock interrupt (EK-D3SYS-PM, §17.5).
      device_wakeup.notify();
  }
  return value;
}

void PelicanIOCTL::write_register(int index, u32 offset, u32 value, u32 mask)
{
  if (index == DenseISDN || index == SparseISDN) {
    if ((support & isdn_reset_n) && (mask & 0xff00))
      isdn.write(offset >> 2, u8(value >> 8));
    return;
  }
  if (index == DenseLANCE || index == SparseLANCE) {
    if ((mask & 0xffff) == 0xffff) { // LANCE programmed I/O transfers a word on D<15:0> (EK-D3SYS-PM, §9.5.2.2).
      if (offset)
        lance.write_rap(u16(value));
      else {
        const bool was_on = lance.transmitter_on();
        lance.write_rdp(u16(value));
        if (!was_on && lance.transmitter_on()) {
          lance_poll_phase_ns = 0;
          device_wakeup.notify();
        }
      }
    }
    return;
  }
  if (index == DenseCSR || index == SparseCSR) {
    if (offset == 0x100) {
      mask &= support_mask;
      const u32 previous = support;
      support = (support & ~mask) | (value & mask);
      if ((previous & ~support) & lance_reset_n)
        lance.reset();
      if ((previous & ~support) & isdn_reset_n)
        isdn.reset();
      if ((previous ^ support) & rtc_reset_n)
        rtc.set_reset(!(support & rtc_reset_n));
      if ((previous & ~support) & scc_reset_n)
        for (auto& controller : scc)
          controller.reset();
    } else if (offset == 0x110) {
      dma_interrupts &= value | ~mask; // SIR<31:28,22:20,16> clears individual DMA reasons on a zero write (EK-D3SYS-PM, §7.3.12).
    } else if (offset == 0x120) {
      interrupt_mask = (interrupt_mask & ~mask) | (value & mask);
    } else if (offset == 0x20) {
      lance_dma_pointer = (lance_dma_pointer & ~mask) | (value & mask);
    } else if (offset == 0x30 || offset == 0x40) {
      auto& pointer = offset == 0x30 ? dma_transmit_pointer : dma_receive_pointer;
      pointer = (pointer & ~mask) | (value & mask);
    } else if (offset == 0x50) {
      // POST tests the R/W pointer even though the 300 has no printer DMA (EK-D3SYS-PM, §7.3.4; EK-PELCN-SV, Table 3-6).
      printer_transmit_pointer = (printer_transmit_pointer & ~mask) | (value & mask);
    } else if (const int slot = isdn_dma_pointer_index(offset); slot >= 0) {
      auto& pointer = isdn_dma_pointers[slot];
      pointer = (pointer & ~mask) | (value & mask);
      if ((slot & 1) && mask)
        isdn_next_valid[slot / 2] = true;
    } else if (offset == 0x140 || offset == 0x150) {
      auto& data = offset == 0x140 ? isdn_tx_data : isdn_rx_data;
      data = ((data & ~mask) | (value & mask)) & 0xffffff; // Only 24 bits enter the serial shifter (EK-D3SYS-PM, §§7.3.15–16).
    } else if (offset == 0x160 || offset == 0x180 || offset == 0x190) {
      auto& slot = offset == 0x160 ? lance_io_slot : scc_dma_slot[offset == 0x190];
      slot = ((slot & ~mask) | (value & mask)) & 0x3ff; // The LANCE I/O and SCC DMA slots supply a chip select and register address (EK-D3SYS-PM, §§7.3.17–19).
    }
    return;
  }
  if (index == DenseTOY || index == SparseTOY) {
    // The TOY port takes byte 0; VMS preserves the sparse LDQ high half on write (EK-D3SYS-PM, §9.5.2.7, Table 76).
    rtc.write(offset >> 2, u8(value));
    return;
  }
  if (!(support & scc_reset_n) || !(mask & 0xff00))
    return;
  const auto channel = (offset & 8) ? Z85C30::Channel::A : Z85C30::Channel::B;
  const u8 byte = static_cast<u8>(value >> 8);
  auto& controller = scc[scc_number(index)];
  if (offset & 4)
    controller.write_data(channel, byte);
  else
    controller.write_control(channel, byte);
}

void PelicanIOCTL::WriteMem(int index, u64 address, int dsize, u64 data)
{
  if (index == DenseROM || index == SparseROM)
    return; // W1 in the write-disable position inhibits FEPROM writes (EK-D3SYS-PM, §9.5.2).
  const bool sparse = is_sparse(index);
  const u32 offset = static_cast<u32>(sparse ? address >> 1 : address);
  // Sparse STQ carries byte enables in the high longword (EK-D3SYS-PM, App. A.1).
  const u32 mask = sparse && dsize == 64 ? enabled_bytes(u32(data >> 32)) : 0xffffffffU;
  refresh_devices();
  write_register(index, offset, u32(data), mask);
  if (!sparse && dsize == 64)
    write_register(index, offset + 4, u32(data >> 32), 0xffffffffU);
  service_scc_dma();
  board.update_io_irq();
  board.update_clock_irq();
  if (index == DenseTOY || index == SparseTOY || index == DenseISDN || index == SparseISDN)
    device_wakeup.notify();
}

u32 PelicanIOCTL::io_interrupts() const
{
  const u32 isdn_irq = isdn.interrupt() ? 1U << 13 : 0; // SIR<13> follows the codec interrupt (EK-D3SYS-PM, §7.3.12).
  return console_strap | dma_interrupts | isdn_irq | (lance_irq ? lance_interrupt : 0) | (scc[0].interrupt() ? scc0_interrupt : 0) | (scc[1].interrupt() ? scc1_interrupt : 0);
}

static u64 ioctl_dma_address(u32 pointer)
{
  return (u64(pointer & 31) << 29) | ((pointer >> 3) & 0x1ffffffc); // IOCTL splits PA<33:29,28:2> across its pointer (EK-D3SYS-PM, §§7.3.1–3).
}

u64 PelicanIOCTL::lance_dma_address(u32 address, unsigned burst_offset)
{
  // LDP<19:5> latches A<15:1> for each descriptor word or FIFO burst (EK-D3SYS-PM, §§7.3.1, 9.5.2.3).
  lance_dma_pointer = (lance_dma_pointer & 0xfff0001fU) | (((address - burst_offset) & 0xfffeU) << 4);
  return (ioctl_dma_address(lance_dma_pointer) + burst_offset) & 0x3fffffffU; // Physical DMA uses PA<29:0> (§9.2.1).
}

bool PelicanIOCTL::lance_read_word(u32 address, u16& value, unsigned burst_offset)
{
  if (!(support & lance_dma_enable))
    return false;
  const u64 physical = lance_dma_address(address, burst_offset);
  if (physical >= board.linear_ram_size()) {
    dma_interrupts |= lance_read_error;
    support &= ~lance_dma_enable;
    return false;
  }
  value = u16(board.ReadMem(physical, 16, this));
  return true;
}

bool PelicanIOCTL::lance_write_word(u32 address, u16 value, unsigned burst_offset)
{
  if (!(support & lance_dma_enable))
    return false;
  const u64 physical = lance_dma_address(address, burst_offset);
  if (physical >= board.linear_ram_size())
    return false;
  board.WriteMem(physical, 16, value, this);
  return true;
}

static u32 ioctl_dma_pointer(u64 address)
{
  return (u32(address) << 3) | ((address >> 29) & 31);
}

void PelicanIOCTL::step_isdn_dma(unsigned slot)
{
  const u32 enable = slot == 0 ? isdn_tx_enable : isdn_rx_enable;
  if (!(support & enable)) return;
  u32& pointer = isdn_dma_pointers[slot];
  const u64 address = ioctl_dma_address(pointer);
  const u64 physical = address & 0x3fffffffU; // Physical TURBOchannel DMA uses PA<29:0> (EK-D3SYS-PM, §9.2.1).
  if (physical >= board.linear_ram_size()) {
    dma_interrupts |= isdn_overrun;
    support &= ~enable;
    return;
  }
  if (!slot)
    isdn_tx_data = u32(board.ReadMem(physical, 32, this)) & 0xffffff;
  else
    board.WriteMem(physical, 32, isdn_rx_data, this);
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

void PelicanIOCTL::advance_isdn(u64 elapsed_ns)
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

void PelicanIOCTL::service_scc_dma()
{
  if (!(support & scc_reset_n) || !(support & (receive_dma_enable | transmit_dma_enable)) || scc_dma_slot[0] != 0x14)
    return; // Slot select 4, register address 1 select the SCC0-B data register (EK-D3SYS-PM, §§7.3.18, 9.5.2.4).
  auto& controller = scc[0];
  const auto channel = Z85C30::Channel::B;
  for (;;) {
    if ((support & receive_dma_enable) && !(dma_interrupts & receive_overrun) && controller.receive_dma_request(channel)) {
      const u64 address = ioctl_dma_address(dma_receive_pointer);
      if (address < board.linear_ram_size()) {
        board.WriteMem(address, 32, u32(controller.read_data(channel)) << 8, this);
        dma_receive_pointer = ioctl_dma_pointer(address + 4);
        if (((address + 4) & 0x7ff) == 0)
          dma_interrupts |= receive_half_page; // The half-page notice is latched at both 2 KiB boundaries (EK-D3SYS-PM, §7.3.12).
        if (((address + 4) & 0xfff) == 0)
          dma_interrupts |= receive_overrun;
        continue;
      }
    }
    if (!(support & transmit_dma_enable) || (dma_interrupts & (transmit_page_end | transmit_read_error))
        || !controller.transmit_dma_request(channel))
      return;
    const u64 address = ioctl_dma_address(dma_transmit_pointer);
    if (address >= board.linear_ram_size()) {
      dma_interrupts |= transmit_read_error;
      return;
    }
    controller.write_data(channel, u8(board.ReadMem(address, 32, this) >> 8)); // Only byte lane 1 feeds the SCC transmitter (EK-D3SYS-PM, §9.5.2.5).
    dma_transmit_pointer = ioctl_dma_pointer(address + 4);
    if (((address + 4) & 0xfff) == 0)
      dma_interrupts |= transmit_page_end;
  }
}

bool PelicanIOCTL::interrupt() const
{
  // SIMR gates the CPU interrupt without clearing the pending SIR bit (EK-D3SYS-PM, §7.3.13).
  return (interrupt_mask & io_interrupts()) != 0;
}

u32 PelicanIOCTL::next_lance_poll_ns() const
{
  return lance.transmitter_on() ? Am7990::poll_interval_ns - lance_poll_phase_ns : 0;
}

void PelicanIOCTL::advance_lance(u64 elapsed_ns)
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
  board.update_io_irq();
}

void PelicanIOCTL::refresh_devices()
{
  if (device_sample == std::chrono::steady_clock::time_point{})
    return;
  const auto now = cSystem->device_access_time();
  if (now > device_sample) {
    const u64 elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - device_sample).count();
    rtc.advance(elapsed);
    serial_clock_ns += elapsed;
    device_sample = now;
    const bool codec_irq = isdn.interrupt();
    const u32 previous_dma = dma_interrupts;
    advance_isdn(elapsed);
    if (isdn.interrupt() != codec_irq || dma_interrupts != previous_dma)
      board.update_io_irq();
    advance_lance(elapsed);
  }
  u8 byte;
  while (mouse.next_byte(byte, serial_clock_ns))
    scc[0].receive(Z85C30::Channel::A, byte);
  while (keyboard.next_byte(byte, serial_clock_ns))
    scc[1].receive(Z85C30::Channel::A, byte);
}

s64 PelicanIOCTL::clock_deadline_ns() const
{
  if (device_sample == std::chrono::steady_clock::time_point{})
    return 0;
  if (rtc.interrupt())
    return -1;
  const u64 remaining = rtc.next_irq_ns();
  return remaining ? std::chrono::duration_cast<std::chrono::nanoseconds>(device_sample.time_since_epoch()).count() + s64(remaining) : 0;
}

void PelicanIOCTL::service_clock()
{
  refresh_devices();
  board.update_clock_irq();
}

void PelicanIOCTL::run_devices()
{
  auto next_poll = std::chrono::steady_clock::now();
  std::unique_lock<std::recursive_mutex> lock(cSystem->get_device_bus_mutex());
  while (device_sample != std::chrono::steady_clock::time_point{}) {
    if (serial_listener && std::chrono::steady_clock::now() >= next_poll) {
      next_poll = std::chrono::steady_clock::now() + std::chrono::milliseconds(10);
      lock.unlock();
      try {
        bool received_break = false;
        if (!serial_listener->service_connection())
          comm_pos = comm_size = 0;
        else if (comm_pos == comm_size) {
          comm_pos = 0;
          comm_size = serial_listener->read_input(comm_input, received_break);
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
    if (comm_pos < comm_size && (support & scc_reset_n) && scc[0].can_receive(Z85C30::Channel::B)) {
      scc[0].receive(Z85C30::Channel::B, comm_input[comm_pos++]);
      service_scc_dma();
    }
    refresh_devices();
    board.update_io_irq();
    board.update_clock_irq();
    const u64 next_clock = rtc.next_irq_ns();
    u64 wait_ns = next_clock ? std::min<u64>(next_clock, LK401::frame_ns) : LK401::frame_ns;
    if (const u32 next_poll = next_lance_poll_ns())
      wait_ns = std::min<u64>(wait_ns, next_poll);
    if (const u32 next_frame = isdn.next_frame_ns())
      wait_ns = std::min<u64>(wait_ns, next_frame);
    const auto deadline = device_sample + std::chrono::nanoseconds(wait_ns); // TOY IRQ1 can recur every 976.5625 µs (EK-D3SYS-PM, §§9.5.2.7, 17.5).
    const auto observed = device_wakeup.generation();
    lock.unlock();
    device_wakeup.wait_until(observed, deadline, std::chrono::microseconds(LK401::frame_ns / 1000));
    lock.lock();
  }
}

void PelicanIOCTL::start_threads()
{
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  if (!device_thread.joinable()) {
    device_sample = cSystem->device_access_time();
    device_thread = std::thread(&PelicanIOCTL::run_devices, this);
  }
}

void PelicanIOCTL::stop_threads()
{
  {
    std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
    if (device_sample != std::chrono::steady_clock::time_point{}) {
      refresh_devices();
      board.update_io_irq();
      device_sample = {};
      board.update_clock_irq();
      device_wakeup.notify();
    }
  }
  if (device_thread.joinable())
    device_thread.join();
}

void PelicanIOCTL::flush_storage()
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

void PelicanIOCTL::check_state()
{
  {
    std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
    if (listener_error)
      std::rethrow_exception(listener_error);
  }
  flush_storage();
}

void PelicanIOCTL::ResetPCI()
{
  support = interrupt_mask = 0;
  dma_transmit_pointer = dma_receive_pointer = dma_interrupts = 0;
  printer_transmit_pointer = 0;
  isdn_next_valid[0] = isdn_next_valid[1] = false;
  isdn_tx_data = isdn_rx_data = isdn_rx_shift = 0;
  for (auto& pointer : isdn_dma_pointers)
    pointer = 0;
  lance_dma_pointer = lance_io_slot = scc_dma_slot[0] = scc_dma_slot[1] = 0;
  lance_poll_phase_ns = 0;
  lance.reset();
  isdn.reset();
  rtc.set_reset(true);
  for (auto& controller : scc)
    controller.reset();
  mouse.reset();
  mouse.rebase_clock(serial_clock_ns);
  keyboard.reset();
  keyboard.rebase_clock(serial_clock_ns);
  board.update_io_irq();
  board.update_clock_irq();
}

void PelicanIOCTL::prepare_snapshot()
{
  mouse.prepare_snapshot();
  keyboard.prepare_snapshot();
}

int PelicanIOCTL::RestoreState(FILE* file)
{
  if (CSystemComponent::RestoreState(file))
    return -1;
  if ((support & ~support_mask) || (dma_interrupts & ~(0xf0000000U | lance_read_error | isdn_overrun | isdn_rx_loaded | isdn_tx_loaded)) || ((lance_io_slot | scc_dma_slot[0] | scc_dma_slot[1]) & ~0x3ffU))
    return -1;
  if (lance.state.rap > 3 || lance_poll_phase_ns >= Am7990::poll_interval_ns)
    return -1;
  if (!isdn.valid_state() || ((isdn_tx_data | isdn_rx_data | isdn_rx_shift) & 0xff000000U))
    return -1;
  return scc[0].valid_state() && scc[1].valid_state() && mouse.valid_state() && keyboard.valid_state() &&
         rtc.valid_state() && rtc.state.reset_held == !(support & rtc_reset_n) ? 0 : -1;
}

void PelicanIOCTL::finalize_restore() noexcept
{
  lance.sync_irq();
  rtc.mark_battery_dirty();
  mouse.rebase_clock(serial_clock_ns);
  keyboard.rebase_clock(serial_clock_ns);
}
