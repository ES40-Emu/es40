/* ES40 emulator -- EISA bus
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

#ifndef ES40_EISA_BUS_H
#define ES40_EISA_BUS_H

#include "ISABus.h"
#include "DMA.h"
#include <array>
#include <functional>
#include <utility>
#include <vector>

class EISABus : public CISABus
{
public:
  struct State {
    u16 enabled_slots = 0;
    // Legacy ISA input at index 0, EISA slots at 1-15.
    u16 irq_requests[16]{};
    u8 drq_requests[16]{};
    u16 lock_requests = 0;
  };

  explicit EISABus(CDMAHost& host, std::function<void(unsigned)> master_granted = {})
    : host(host), master_granted(std::move(master_granted)) {}
  State& snapshot_state() noexcept { return state; }
  void reset();
  void bind_dma(CDMA& controller);
  const CSystemComponent* isa_decode_owner() const noexcept override;
  void register_isa_io(CSystemComponent& device, int index, u16 port, u32 length) override;
  void set_isa_memory_window(CSystemComponent& device, int index, u32 base, u32 length, int max_dsize);
  // Register the maximum native I/O width in bits.
  void register_eisa_io(CSystemComponent& device, int index, u16 port, u32 length, int max_dsize);
  // Product ID bytes are in ascending port order.
  void register_slot_id(unsigned slot, const std::array<u8, 4>& product_id);
  // Attach an I/O range after the card registers its slot ID.
  void register_slot_io(unsigned slot, CSystemComponent& device, int index,
    u16 port, u32 length, int max_dsize);
  // Register a memory range with its maximum native width in bits.
  void register_eisa_mem(CSystemComponent& device, int index, u32 address, u32 length, int max_dsize);
  // Slot cards decode their programmed memory windows within the registered range (EK-DE422-OM, Table A-1).
  void register_slot_mem(unsigned slot, CSystemComponent& device, int index, u32 address, u32 length, int max_dsize);
  bool slot_enabled(unsigned slot) const noexcept;
  // Data size in bits of the slave at an address; a slave giving no size signal is 8-bit.
  int io_slave_width(u16 port) const noexcept;
  int mem_slave_width(u32 address, int dsize = 8, bool write = false) const noexcept;
  IsaIoDecode isa_io_decode(u32 port) const noexcept override;
  // Cards report IRQ and DRQ levels under the device-bus lock, even while disabled.
  void set_slot_irq(unsigned slot, int irq, bool asserted);
  void set_isa_irq(int irq, bool asserted) override;
  void set_slot_drq(unsigned slot, int channel, bool asserted);
  void set_isa_drq(int channel, bool asserted) override;

  // Native cards use these calls under the device-bus lock for each DMA service cycle.
  bool slot_dma_can_send(unsigned slot, int channel) const;
  bool slot_dma_can_recv(unsigned slot, int channel) const;
  CDMA::SDMA_result slot_dma_send_unit(unsigned slot, int channel, u32 data, bool eop = false);
  CDMA::SDMA_result slot_dma_recv_unit(unsigned slot, int channel, u16& data, bool eop = false);
  CDMA::SDMA_result slot_dma_recv_unit(unsigned slot, int channel, u32& data, bool eop = false);
  CDMA::SDMA_result slot_dma_eop(unsigned slot, int channel);
  // A bus master in an enabled slot reads or writes system memory at an EISA address, under the device-bus lock.
  bool slot_master_read(unsigned slot, u32 address, void* dest, size_t bytes);
  bool slot_master_write(unsigned slot, u32 address, const void* source, size_t bytes);
  // A master asserts LOCK(L) on A59 to signal a pending lock (PB22H-KB, p. 3-2 and Table B-5).
  void set_slot_lock(unsigned slot, bool asserted);
  bool lock_pending() const noexcept { return state.lock_requests != 0; }

  // Unclaimed logical port reads leave data untouched.
  bool read_port(u16 port, u8& data);
  bool write_port(u16 port, u8 data) { return write_port(port, 8, data); }
  bool read_port(u16 port, int dsize, u16& data);
  bool read_port(u16 port, int dsize, u32& data);
  bool write_port(u16 port, int dsize, u32 data);
  // Unclaimed memory reads leave data untouched.
  bool read_mem(u32 address, int dsize, u32& data);
  bool write_mem(u32 address, int dsize, u32 data);

private:
  // Legacy ISA devices get the controller through CISABus.
  CDMA* dma_controller() noexcept override { return dma; }

  struct IoRange {
    CSystemComponent* device; // Null for the slot ID and control registers.
    int index;
    u16 base;
    u32 length;
    int max_dsize;
    unsigned slot;
    u32 product_id = 0;
  };

  struct MemRange {
    CSystemComponent* device;
    int index;
    u32 base;
    u32 length;
    int max_dsize;
    unsigned slot;
  };

  struct RequestLines {
    u16 irqs;
    u8 drqs;
  };

  void register_io(unsigned owner_slot, CSystemComponent& device, int index,
    u16 port, u32 length, int max_dsize);
  void register_mem(unsigned slot, CSystemComponent& device, int index,
    u32 address, u32 length, int max_dsize);
  bool slot_registered(unsigned slot) const noexcept;
  bool slot_allows_dma(unsigned slot, int channel) const;
  bool grant_master(unsigned slot, size_t bytes);
  RequestLines active_requests() const noexcept;
  void update_request_lines(RequestLines previous);
  template <typename Mask>
  void set_request(Mask& requests, int line, bool asserted);
  const IoRange* find_io(u32 port, unsigned bytes = 1) const noexcept;
  const IoRange* decode_io(u16 port, int dsize, bool write) const noexcept;
  const MemRange* decode_mem(u32 address, int dsize, bool write, bool sizing = false) const noexcept;
  std::vector<IoRange> io_ranges;
  std::vector<MemRange> mem_ranges;
  State state;
  CDMAHost& host;
  std::function<void(unsigned)> master_granted;
  CDMA* dma = nullptr;
};

#endif
