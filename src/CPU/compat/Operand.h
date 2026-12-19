/* ES40 emulator -- bounded compatibility instruction decoding
 * Copyright (C) 2026 by gdwnldsKSC
 * All rights reserved.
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
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */
#ifndef ES40_COMPAT_OPERAND_H
#define ES40_COMPAT_OPERAND_H

#include "Opcode.h"

namespace compat {

enum class DecodeStatus : std::uint8_t {
  Ok, Truncated, ReservedOpcode, ReservedMode, Unpredictable
};

enum class Mode : std::uint8_t {
  Literal, Register, RegisterDeferred, AutoDecrement, AutoIncrement,
  AutoIncrementDeferred, Displacement, DisplacementDeferred, Immediate,
  Absolute, Relative, RelativeDeferred, Branch
};

inline constexpr std::uint8_t no_register = 0xff;

struct DecodedOperand {
  Mode mode = Mode::Literal;
  std::uint8_t length = 0; // Includes any index prefix and extension bytes.
  std::uint8_t reg = no_register;
  std::uint8_t index = no_register; // Add scaled index after indirection.
  std::int8_t register_delta = 0; // Negative before access, positive after.
  std::int32_t displacement = 0;
  // Branch target, address of inline bytes, or absolute/relative base address
  // before any deferred read or indexing. Register bases remain unresolved.
  std::uint32_t address = 0;
  std::array<std::uint8_t, 16> value{}; // Literal or immediate, low byte first.
};

struct DecodedInstruction {
  std::uint16_t code = 0;
  const Opcode* descriptor = nullptr;
  std::array<DecodedOperand, max_operands> operands{};
  std::uint32_t next_pc = 0;
  std::size_t length = 0;
};

// PC names the first supplied byte. Both functions leave the result untouched
// on failure. Decoding never reads data memory or applies register updates.
[[nodiscard]] DecodeStatus decode_operand(OperandSpec spec,
    const std::uint8_t* bytes, std::size_t size, std::uint32_t pc,
    DecodedOperand& result) noexcept;

[[nodiscard]] DecodeStatus decode_instruction(const std::uint8_t* bytes,
    std::size_t size, std::uint32_t pc, DecodedInstruction& result) noexcept;

} // namespace compat

#endif
