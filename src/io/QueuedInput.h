/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2026 by gdwnldsKSC
 *
 * WWW    : https://github.com/ES40-Emu/es40
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * Although this is not required, the author would appreciate being notified of,
 * and receiving any modifications you may make to the source code that might serve
 * the general public.
 *
 * Parts of this file are based upon Bochs, which is Copyright (C) 2002
 * MandrakeSoft S.A., originally distributed under the GNU Lesser General
 * Public License, version 2 or later.
 */

#ifndef ES40_QUEUED_INPUT_H
#define ES40_QUEUED_INPUT_H

#include "datatypes.h"
#include <array>
#include <cstddef>

class QueuedInput
{
public:
  virtual ~QueuedInput() = default;

  struct InputEvent
  {
    enum class Type { Key, Mouse };
    Type type = Type::Key;
    u32 key = 0;
    int dx = 0, dy = 0, dz = 0;
    unsigned buttons = 0; // Left=1, right=2, middle=4.
  };

  enum class InputResult { Accepted, Full, Invalid, Unavailable };
  static constexpr size_t INPUT_CAPACITY = 256;
  static constexpr size_t INPUT_SOURCES = 4;

  struct InputStatus
  {
    u64 id = 0;
    size_t pending = 0, delivered = 0, cancelled = 0;
  };

  virtual InputResult queue_input(const InputEvent* events, size_t count, u64* batch_id = nullptr,
    const unsigned* expected_buttons = nullptr, size_t source = 0) = 0;
  virtual bool input_status(u64 id, InputStatus& status) = 0;
  virtual void release_input(size_t source) = 0;
  virtual unsigned input_buttons(size_t source = 0) = 0;
  virtual const char* mouse_name() const = 0;

protected:
  size_t begin_batch(size_t count, u64& id)
  {
    if (last_input_batch == (u64)-1)
      return 0;
    size_t slot = INPUT_CAPACITY;
    for (size_t index = 0; index < INPUT_CAPACITY; ++index) {
      const auto& batch = input_history[index];
      if (!batch.id) {
        slot = index;
        break;
      }
      if (!batch.pending && (slot == INPUT_CAPACITY || batch.id < input_history[slot].id))
        slot = index;
    }
    if (slot == INPUT_CAPACITY)
      return 0;
    id = ++last_input_batch;
    input_history[slot] = {id, count, 0, 0};
    return slot + 1;
  }

  bool lookup_batch(u64 id, InputStatus& status) const
  {
    for (const auto& batch : input_history)
      if (id && batch.id == id) {
        status = batch;
        return true;
      }
    return false;
  }

  void finish_batch_event(size_t tag, bool cancelled)
  {
    if (!tag) return;
    auto& batch = input_history[tag - 1];
    --batch.pending;
    if (cancelled)
      ++batch.cancelled;
    else
      ++batch.delivered;
  }

private:
  std::array<InputStatus, INPUT_CAPACITY> input_history{};
  u64 last_input_batch = 0;
};

#endif
