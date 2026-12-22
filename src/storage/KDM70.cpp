/* ES40 emulator -- KDM70 XMI disk controller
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
#include "KDM70.h"
#include "Disk.h"
#include <vector>

namespace
{
constexpr u32 software = 30, hardware = 0x11; // V3.0, T2022/T2023 revision 1.
constexpr u32 xdev = (software << 24) | (hardware << 16) | 0x0c22;
constexpr u32 port_model = 27;
constexpr u32 owned = 0x80000000, flag = 0x40000000;
constexpr u32 block_size = 512;

enum MscpCommand : u32
{
  get_status = 3, set_controller = 4, available = 8, bring_online = 9,
  set_unit = 10, access_blocks = 16, erase_blocks = 18, read_blocks = 33, write_blocks = 34
};

enum MscpStatus : u32
{
  success = 0, offline = 3, no_volume = 0x23, unit_available = 4, drive_error = 11,
  already_online = 0x100, software_protected = 0x1006, write_protected = 0x2006,
  invalid_opcode = 0x801,
  invalid_count = 0xc01, invalid_lbn = 0x1c01, host_nxm = 0x69, bad_map = 0xa9
};

// MSCP supports a physical byte address or a mapped buffer. In mapped
// mode the second buffer longword points at a list of 32-bit PTEs.
u32 transfer(CDisk& disk, const CKDM70::Dma& dma, u32 opcode, u32 lbn,
             u32 address, u32 map, u32 page_size, u32 count, u32& transferred)
{
  const bool write = opcode != read_blocks;
  const bool mapped = opcode != erase_blocks && (address & 0x80000000);
  if (mapped && (map & 3)) return bad_map;
  // The offset is relative to the mapped buffer, not just its first page.
  // VMS paging I/O can start several entries into a shared PTE list.
  u64 pte_address = u64(map) + ((address & 0x7fffffffu) / page_size) * 4;
  if (!count) return success;
  if (!disk.seek_byte(off_t_large(lbn) * block_size))
    return drive_error;

  // Gather the entire write before touching the disk. A host page boundary
  // need not be a sector boundary. Only the last sector gets zero padding.
  const u32 size = write ? (count + block_size - 1) & ~(block_size - 1) : count;
  std::vector<u8> buffer(size);
  if (!write && disk.read_bytes(buffer.data(), size) != size)
    return drive_error;
  u32 pos = 0;
  // ERASE writes the zero-filled buffer without accessing guest memory.
  while (opcode != erase_blocks && pos < count)
  {
    u32 bytes = count - pos;
    if (mapped)
    {
      if (pte_address > 0xfffffffcu) return bad_map;
      u32 pte;
      if (!dma.read(u32(pte_address), pte) || !(pte & 0x80000000))
        return bad_map;
      pte_address += 4;
      const u32 offset = address & (page_size - 1);
      const u64 base = u64(pte & 0x7fffff) * page_size;
      if (base > 0xffffffffu) return bad_map;
      address = u32(base) | offset;
      if (bytes > page_size - offset)
        bytes = page_size - offset;
    }
    const u32 end = pos + bytes;
    while (pos < end)
    {
      const u32 pa = address & ~3u;
      u32 word = 0;
      // Preserve the other bytes on partial transfers into host memory.
      if ((write || address != pa || end - pos < 4) && !dma.read(pa, word))
        return host_nxm;
      do
      {
        const u32 shift = (address & 3) * 8;
        if (write)
          buffer[pos] = u8(word >> shift);
        else
          word = (word & ~(0xffu << shift)) | (u32(buffer[pos]) << shift);
        ++address;
        ++pos;
      } while ((address & 3) && pos < end);
      if (!write) {
        if (!dma.write(pa, word)) return host_nxm;
        transferred = pos;
      }
    }
  }
  if (write) {
    const size_t stored = disk.write_bytes(buffer.data(), size);
    transferred = stored < count ? u32(stored) : count;
    if (stored != size) return drive_error;
    disk.flush();
  }
  return success;
}
}

// Longword zero of both packets is the port header. The MSCP reference
// number follows it and the message length excludes the port header.
void CKDM70::command(const Dma& dma, const u32* cmd, u32* rsp)
{
  // Allow up to 128 mapped pages per request, with a 1 MiB buffer cap.
  const u32 max_transfer = 128 * (page_size < 8192 ? page_size : 8192);
  const u32 opcode = cmd[3] & 0xff;
  u32 unit = cmd[2] & 0xffff;
  if (opcode == get_status && (cmd[3] & 0x10000)) {
    // The console ends its scan when NEXT UNIT wraps to plug zero,
    // even when only the system disk on plug one has media.
    const u32 last = get_disk(0, 1) ? 1 : 0;
    if (unit > last) unit = 0;
  }
  const u32 connection = cmd[0] & 0xff000000;
  rsp[0] = connection | 0x10000 | 12; // Return one command credit.
  rsp[1] = cmd[1];
  rsp[2] = unit;
  rsp[3] = opcode | 0x80;

  if (opcode == set_controller)
  {
    rsp[0] = connection | 0x40000 | 32;
    rsp[4] = 0x80000000; // Controller handles bad block replacement.
    rsp[5] = (hardware << 24) | (software << 16) | 120;
    rsp[7] = (1u << 24) | (port_model << 16);
    rsp[8] = max_transfer;
    return;
  }
  // The tape connection has its own unit number space.
  CDisk* disk = get_disk(0, unit);
  if (connection || !disk || !disk->is_ready())
  {
    const bool empty = !connection && unit == 0 && get_disk(0, 1);
    rsp[3] |= (empty ? no_volume : offline) << 16;
    return;
  }

  const u32 blocks = u32(disk->get_byte_size() / block_size);
  u32 status = success;
  switch (opcode)
  {
  case available:
    // VMS releases the system disk before waiting for a console halt.
    if (online[unit]) disk->flush_storage();
    online[unit] = protected_unit[unit] = false;
    break;

  case get_status:
  case bring_online:
  case set_unit:
    if (opcode == bring_online)
    {
      status = online[unit] ? already_online : success;
      online[unit] = true;
    }
    else if (!online[unit])
      status = unit_available;

    // A repeated ONLINE reports existing flags. Only a new ONLINE or
    // SET UNIT can request software write protection (MD_SWP, UF_WPS).
    if ((opcode == bring_online || opcode == set_unit) && status == success)
      protected_unit[unit] = (cmd[3] & 0x40000) && (cmd[4] & 0x10000000);

    // RA92 SDI identity and geometry, with capacity from the attached image.
    rsp[4] = 0x80000000 | unit; // Controller replacement and multi-unit code.
    if (protected_unit[unit]) rsp[4] |= 0x10000000;
    if (disk->ro()) rsp[4] |= 0x20000000; // Hardware write protection.
    rsp[6] = unit; // Unique unit ID, low longword.
    rsp[7] = 0x021d0000;
    rsp[8] = 0x2564105c;
    rsp[9] = unit;
    if (opcode == get_status)
    {
      rsp[0] = 0x10000 | 48;
      rsp[10] = (13u << 16) | 73;
      rsp[11] = 1;
      rsp[12] = (0x101u << 16) | 949;
    }
    else
    {
      rsp[0] = 0x10000 | 44;
      rsp[10] = blocks;
      rsp[11] = unit + 1;
    }
    break;

  case access_blocks:
  case erase_blocks:
  case read_blocks:
  case write_blocks:
    rsp[0] = 0x10000 | 32;
    if (!online[unit])
      status = unit_available;
    else if ((opcode == write_blocks || opcode == erase_blocks) && disk->ro())
      status = write_protected;
    else if ((opcode == write_blocks || opcode == erase_blocks) && protected_unit[unit])
      status = software_protected;
    else if ((cmd[0] & 0xffff) < 32 || cmd[4] > max_transfer)
      status = invalid_count;
    else if (cmd[8] >= blocks || (cmd[4] + block_size - 1) / block_size > blocks - cmd[8])
      status = invalid_lbn;
    else if (opcode == access_blocks)
      rsp[4] = cmd[4];
    else
      status = transfer(*disk, dma, opcode, cmd[8],
                        cmd[5], cmd[6], page_size, cmd[4], rsp[4]);
    break;

  default:
    status = invalid_opcode;
    break;
  }
  rsp[3] |= status << 16;
}

void CKDM70::reset()
{
  interrupt = false;
  sa = 0x0808; // STEP 1, extended interrupt vector via the port descriptor.
  page_size = block_size;
  comm = step1 = cmd_index = rsp_index = pd = 0;
  for (auto& state : online) state = false;
  for (auto& state : protected_unit) state = false;
}

// The XMI port descriptor supplies the IPL mask and high vector bits.
// The remaining vector bits are carried by the initial SA handshake.
u32 CKDM70::take_interrupt()
{
  if (!interrupt) return 0;
  interrupt = false;
  return (pd & 0xf0000) | ((pd >> 10) & 0xfc00) |
         ((step1 >> 6) & 0x200) | ((step1 & 0x7f) << 2);
}

// KDM70 Controller Service Manual, Appendix C, XMI node space offsets.
bool CKDM70::read(u32 offset, u32& data, const Dma& dma)
{
  data = 0;
  switch (offset)
  {
  case 0x00: data = xdev; break;
  case 0x04: // XBE
  case 0x08: // XFADR
  case 0x2c: // XFAER
    break;
  case 0x40:
  case 0x4c:
    return poll(dma);
  case 0x44: data = sa; break;
  case 0x48: data = pd; break;
  default: return false;
  }
  return true;
}

bool CKDM70::write(u32 offset, u32 data, const Dma& dma)
{
  switch (offset)
  {
  case 0x04:
    if (data & 0x60000000) // NRST or NHALT
      reset();
    return true;
  case 0x40: return poll(dma); // Soft initialization requires a subsequent NHALT.
  case 0x44: break;
  case 0x48: pd = data; return true;
  case 0x4c: return true;
  default: return false;
  }

  // XMI uses the four-step SSP handshake without the U/Q bus valid bit.
  switch (sa & 0xf800)
  {
  case 0x0800:
    step1 = data & 0xffff;
    sa = 0x1000 | (step1 >> 8);
    break;
  case 0x1000:
    comm = data & 0xfffc;
    sa = 0x2000 | (step1 & 0xff);
    break;
  case 0x2000:
    comm |= (data & 0x7fff) << 16;
    sa = 0x4000 | (port_model << 4) | ((xdev >> 24) & 15);
    break;
  case 0x4000:
    if (data & 1) { // GO
      // Extended initialization supplies the mapped page size in units
      // of 512 bytes, encoded as a power of two before the response ring.
      if (data & 0x400) {
        u32 params;
        if (!dma.read(comm - 8, params)) {
          sa = 0x8006;
          break;
        }
        page_size = block_size << ((params >> 20) & 15);
      }
      sa = 0;
    }
    break;
  }
  // With IE set, the host waits for an interrupt at steps 2, 3 and 4.
  if ((step1 & 0x80) && (sa & 0x7000)) interrupt = true;
  return true;
}

bool CKDM70::poll(const Dma& dma)
{
  if (sa)
    return true;

  const u32 responses = 1u << ((step1 >> 8) & 7);
  const u32 commands = 1u << ((step1 >> 11) & 7);
  for (u32 n = 0; n < commands; ++n)
  {
    const u32 ca = comm + (responses + cmd_index) * 4;
    const u32 ra = comm + rsp_index * 4;
    u32 cd, rd;
    if (!dma.read(ca, cd))
    {
      sa = 0x8006; // Queue read error.
      break;
    }
    if (!(cd & owned))
      break;
    if (!dma.read(ra, rd))
    {
      sa = 0x8006;
      break;
    }
    if (!(rd & owned))
      break;

    // Both descriptor addresses point just past the four-byte SSP header.
    const u32 cp = (cd & 0x3ffffffc) - 4;
    const u32 rp = (rd & 0x3ffffffc) - 4;
    u32 cmd[9] = {}, rsp[13] = {};
    for (u32 i = 0; i < 9; ++i)
    {
      if (!dma.read(cp + i * 4, cmd[i]))
      {
        sa = 0x8001; // Packet read error.
        return true;
      }
      if (i * 4 >= (cmd[0] & 0xffff))
        break;
    }
    command(dma, cmd, rsp);
    for (u32 i = 0; i <= (rsp[0] & 0xffff) / 4; ++i)
    {
      if (!dma.write(rp + i * 4, rsp[i]))
      {
        sa = 0x8002; // Packet write error.
        return true;
      }
    }

    // Publish the response before returning descriptor ownership to the host.
    auto complete = [&](u32 addr, u32 desc, u32 transition) {
      if (!dma.write(addr, (desc & ~owned) | flag))
        return false;
      if (desc & flag)
      {
        u32 flags;
        if (!dma.read(comm - 4, flags) || !dma.write(comm - 4, flags | transition))
          return false;
        if (step1 & 0x80) interrupt = true;
      }
      return true;
    };
    if (!complete(ca, cd, 1) || !complete(ra, rd, 1u << 16))
    {
      sa = 0x8007; // Queue write error.
      break;
    }
    cmd_index = (cmd_index + 1) % commands;
    rsp_index = (rsp_index + 1) % responses;
  }
  return true;
}
