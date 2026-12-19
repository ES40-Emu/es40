/* ES40 emulator -- DEC 3000 TURBOchannel Dual SCSI ASIC with NCR 53C94 controllers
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
#include "system/TCDS53C94.h"
#include "storage/Disk.h"
#include "storage/SCSIBus.h"

static constexpr u32 asc_offset = 0x80000;
static constexpr u32 dma_enable = 1U << 8;
static constexpr u32 cir_dreq = 1U << 16;
static constexpr u32 cir_irq = 1U << 18;
static constexpr u32 prefetch_irq = 1U << 20;
static constexpr u32 dma_error = 1U << 22;
static constexpr u8 read_prefetch = 0x40;
static constexpr u8 write_memory = 0x80;

TCDS53C94::TCDS53C94(CConfigurator* cfg, TurboChannel::Slot connection, Channels channels)
  : Dec3000TCDS(cfg, connection), CDiskController(int(channels), 8), bus_count(unsigned(channels))
{
  // The 300 has channel A only; the 400/500 have two independent 25 MHz 53C94s (EK-D3SYS-PM, Table 35).
  for (unsigned bus = 0; bus < bus_count; ++bus)
    controllers[bus].emplace(*this, cfg, bus);
}

TCDS53C94::Controller::Controller(TCDS53C94& host, CConfigurator* cfg, unsigned index)
  : bridge(host), bus(index), port(host.channel[index]), scsi(new CSCSIBus(cfg, host.cSystem)),
    asc(machine_config{}, index ? "asc1" : "asc", nullptr, 25000000)
{
  asc.set_save_owner(bridge);
  asc.set_busmd(ncr53c94_device::BUSMD_3); // The TCDS uses 16-bit NCR DMA transfers (EK-D3SYS-PM, §§8.2.6, 9.6.3).
  asc.scsi_register(0, scsi, 7);
  asc.drq_handler_cb().set([this](int level) {
    if (level) bridge.cir |= (bridge.imer << 16) & (cir_dreq << bus);
  });
  asc.irq_handler_cb().set([this](int level) {
    if (level) pending_irq = true;
  });
  bridge.save_item(lane, "lane", bus);
  bridge.save_item(buffer_index, "buffer_index", bus);
  bridge.save_item(prefetched, "prefetched", bus);
  bridge.save_item(first_partial, "first_partial", bus);
  bridge.save_item(pending_irq, "pending_irq", bus);
}

void TCDS53C94::init()
{
  for (unsigned bus = 0; bus < bus_count; ++bus)
    controllers[bus]->asc.start();
  ResetPCI();
}

void TCDS53C94::register_disk(CDisk* disk, int bus, int id)
{
  if (bus < 0 || unsigned(bus) >= bus_count || id < 0 || id >= 7)
    FAILURE(Configuration, "TCDS requires an installed SCSI bus and target 0 through 6 (host ID 7)");
  CDiskController::register_disk(disk, bus, id);
  disk->scsi_register(0, controllers[bus]->scsi, id);
  disk->scsi_reset();
}

int TCDS53C94::asc_bus(int index, u64 address) const noexcept
{
  // NCR registers require sparse I/O; channel B is 0x100 dense bytes above A (EK-D3SYS-PM, §§8.3, 9.6.2).
  if (index != Sparse || address < asc_offset * 2)
    return -1;
  const u64 offset = address - asc_offset * 2;
  return (offset >> 9) < bus_count && (offset & 0x1ff) < 128 ? int(offset >> 9) : -1;
}

bool TCDS53C94::decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept
{
  if (asc_bus(index, address) >= 0)
    return (dsize == 32 || dsize == 64) && !(address & 7);
  return Dec3000TCDS::decodes_memory_access(index, address, dsize, write);
}

u64 TCDS53C94::ReadMem(int index, u64 address, int dsize)
{
  refresh_controller();
  u64 data;
  const int bus = asc_bus(index, address);
  if (bus >= 0) {
    data = (cir & (dma_reset_n << bus)) && (slot.sparse_read_lanes() & 0xff)
      ? controllers[bus]->asc.read((address >> 3) & 15) : 0;
    if (dsize == 64)
      data |= data << 32;
  } else
    data = Dec3000TCDS::ReadMem(index, address, dsize);
  service_dma();
  return data;
}

void TCDS53C94::WriteMem(int index, u64 address, int dsize, u64 data)
{
  refresh_controller();
  const int selected = asc_bus(index, address);
  if (selected >= 0) {
    if (cir & (dma_reset_n << selected))
      controllers[selected]->asc.write((address >> 3) & 15, u8(data)); // NCR register writes ignore byte enables (EK-D3SYS-PM, §8.3).
  } else {
    const u32 previous_cir = cir;
    const u32 previous_imer = imer;
    Dec3000TCDS::WriteMem(index, address, dsize, data);
    const u32 enabled = (~previous_imer & imer) << 16;
    for (unsigned bus = 0; bus < bus_count; ++bus) {
      auto& controller = *controllers[bus];
      if (previous_cir & ~cir & (dma_reset_n << bus))
        controller.reset();
      if (controller.asc.drq_state()) cir |= enabled & (cir_dreq << bus);
      if (controller.asc.irq_state() && (enabled & ((cir_irq | prefetch_irq) << bus)))
        controller.pending_irq = true;
    }
  }
  service_dma();
}

void TCDS53C94::ResetPCI()
{
  Dec3000TCDS::ResetPCI();
  for (unsigned bus = 0; bus < bus_count; ++bus)
    controllers[bus]->reset();
}

void TCDS53C94::Controller::reset()
{
  asc.reset();
  lane = buffer_index = prefetched = 0;
  first_partial = pending_irq = false;
}

void TCDS53C94::Controller::dma_write_byte(u8 data, u64 physical)
{
  const u32 byte = u32(data) << (8 * lane);
  if (first_partial) {
    port.first |= byte | (1U << lane); // DUD0 reports leading byte lanes for software to merge (EK-D3SYS-PM, §8.2.5).
  } else {
    u32& word = port.buffer[buffer_index];
    if (!lane) word = 0;
    word |= byte;
    if (lane == 3) {
      bridge.cSystem->WriteMem(physical, 32, word, &bridge);
      port.last = 0;
    } else {
      port.last = word | (((2U << lane) - 1) << 24); // DUD1 exposes the final partial longword (EK-D3SYS-PM, §8.2.6).
    }
  }
  advance_dma_address();
}

u8 TCDS53C94::Controller::dma_read_byte(u64 physical)
{
  if (!prefetched) fill_read_buffer(physical);
  const u8 data = u8(port.buffer[buffer_index] >> (8 * lane));
  advance_dma_address();
  return data;
}

void TCDS53C94::Controller::advance_dma_address()
{
  if (++lane == 4) {
    lane = 0;
    first_partial = false;
    ++port.address;
    buffer_index = (buffer_index + 1) & 31;
    if (prefetched) --prefetched;
  }
  port.control = (port.control & ~3U) | lane; // DIC<1:0> holds the DMA byte offset (EK-D3SYS-PM, §8.2.4).
}

void TCDS53C94::Controller::fill_read_buffer(u64 physical)
{
  const unsigned limit = (port.control & read_prefetch) ? 32 : 1; // DIC<6> enables DMA read prefetch (EK-D3SYS-PM, §8.2.4).
  for (unsigned word = 0; word < limit; ++word) {
    const u64 address = physical + 4 * word;
    // Re-translate at the smallest TC0 page boundary (EK-D3SYS-PM, §§3.3.2, 9.2.2).
    if ((word && !(address & 0x1ff)) || bridge.cSystem->ram_offset(address) == ~u64{0})
      break;
    port.buffer[(buffer_index + word) & 31] = u32(bridge.cSystem->ReadMem(address, 32, &bridge));
    ++prefetched;
  }
}

void TCDS53C94::Controller::service_dma()
{
  u32& cir = bridge.cir;
  const u32 imer = bridge.imer;
  const u32 enable = dma_enable << bus;
  const u32 error = dma_error << bus;
  const u32 prefetch_bit = prefetch_irq << bus;
  const bool receiving = (port.control & write_memory) != 0;
  while ((cir & enable) && asc.drq_state() && receiving == asc.dma_to_memory()) {
    if (!port.active) {
      port.active = true;
      lane = port.control & 3;
      first_partial = lane != 0;
      prefetched = buffer_index = 0;
      port.first = port.last = 0;
    }
    // Both channels share one TURBOchannel DMA mapping but have separate SDAs (EK-D3SYS-PM, §§3.3.1, 8.2.3).
    const u64 address = u64(port.address) << 2;
    const auto low = bridge.slot.dma_address(address, receiving);
    const auto high = lane == 3 ? bridge.slot.dma_address(address + 4, receiving) : low;
    if (!low || !high || bridge.cSystem->ram_offset(*low) == ~u64{0} || bridge.cSystem->ram_offset(*high) == ~u64{0}) {
      cir |= (imer << 16) & error;
      break;
    }
    if (receiving) {
      const u16 data = asc.dma16_r();
      dma_write_byte(u8(data), *low);
      dma_write_byte(u8(data >> 8), *high);
    } else {
      const u8 first = dma_read_byte(*low);
      const u8 second = dma_read_byte(*high);
      asc.dma16_w(first | (u16(second) << 8));
    }
  }
  if (cir & imer & error)
    cir &= ~enable; // An unmasked DMA error disables its channel (EK-D3SYS-PM, §8.2.1).
  const bool prefetch = ((imer << 16) & prefetch_bit) != 0;
  if (pending_irq && (!(cir & enable) || !asc.drq_state()) && !(prefetch && (cir & prefetch_bit))) {
    pending_irq = port.active = false;
    cir |= (imer << 16) & (cir_irq << bus); // Post the NCR interrupt after pending DMA has drained (EK-D3SYS-PM, §8.2.1).
    if (prefetch && asc.irq_state()) {
      const u32 status = asc.read(4);
      const u32 fifo = asc.read(7);
      const u32 reason = asc.read(5); // Reading the interrupt register acknowledges the NCR (EK-D3SYS-PM, §9.6.5.2).
      port.control = (port.control & 0xff) | (status << 8) | (fifo << 16) | (reason << 24); // DEC OSF/1 dme_tcds_94_dma.c, tcds_dma_enable.
      cir |= prefetch_bit;
    }
  }
}

void TCDS53C94::service_dma()
{
  for (unsigned bus = 0; bus < bus_count; ++bus)
    controllers[bus]->service_dma();
  slot.irq_changed();
}

void TCDS53C94::refresh_controller()
{
  if (device_sample == std::chrono::steady_clock::time_point{})
    return;
  const auto now = cSystem->device_access_time();
  if (now > device_sample) {
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - device_sample).count();
    for (unsigned bus = 0; bus < bus_count; ++bus)
      controllers[bus]->asc.advance(elapsed);
    device_sample = now;
    service_dma();
  }
}

void TCDS53C94::start_threads()
{
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  device_sample = cSystem->device_access_time();
}

void TCDS53C94::stop_threads()
{
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  refresh_controller();
  device_sample = {};
}

void TCDS53C94::check_state()
{
  std::lock_guard<std::recursive_mutex> guard(cSystem->get_device_bus_mutex());
  refresh_controller();
}

int TCDS53C94::RestoreState(FILE* file)
{
  if (CSystemComponent::RestoreState(file))
    return -1;
  for (unsigned bus = 0; bus < bus_count; ++bus) {
    const auto& controller = *controllers[bus];
    if (controller.lane >= 4 || controller.buffer_index >= 32 || controller.prefetched > 32 || !controller.asc.valid_state())
      return -1;
  }
  return 0;
}
