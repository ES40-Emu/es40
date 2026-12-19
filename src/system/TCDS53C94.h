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

#ifndef ES40_TCDS53C94_H
#define ES40_TCDS53C94_H

#include "system/Dec3000TCDS.h"
#include "storage/DiskController.h"
#include "storage/NCR53C94.h"
#include <chrono>
#include <optional>

class CSCSIBus;

class TCDS53C94 final : public Dec3000TCDS, public CDiskController
{
public:
  enum class Channels { A = 1, AB = 2 };
  TCDS53C94(CConfigurator* cfg, TurboChannel::Slot connection, Channels channels);
  void init() override;
  void register_disk(CDisk* disk, int bus, int id) override;
  bool decodes_memory_access(int index, u64 address, int dsize, bool write) const noexcept override;
  u64 ReadMem(int index, u64 address, int dsize) override;
  void WriteMem(int index, u64 address, int dsize, u64 data) override;
  void ResetPCI() override;
  void start_threads() override;
  void stop_threads() override;
  void check_state() override;
  int RestoreState(FILE* file) override;

private:
  struct Controller {
    Controller(TCDS53C94& bridge, CConfigurator* cfg, unsigned bus);
    void reset();
    void service_dma();
    void dma_write_byte(u8 data, u64 physical);
    u8 dma_read_byte(u64 physical);
    void advance_dma_address();
    void fill_read_buffer(u64 physical);

    TCDS53C94& bridge;
    const unsigned bus;
    Channel& port;
    CSCSIBus* scsi;
    ncr53c94_device asc;
    u8 lane = 0;
    u8 buffer_index = 0;
    u8 prefetched = 0;
    bool first_partial = false;
    bool pending_irq = false;
  };

  int asc_bus(int index, u64 address) const noexcept;
  void refresh_controller();
  void service_dma();
  const unsigned bus_count;
  std::optional<Controller> controllers[2];
  std::chrono::steady_clock::time_point device_sample{};
};

#endif
