/* ES40 emulator -- compatibility operand specifiers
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
#include "Operand.h"

#include <cstring>

namespace compat {
namespace {

constexpr unsigned pc_register = 15;

// Callers check the complete extension first. No host alignment is required.
std::uint32_t read_unsigned(const std::uint8_t* bytes, unsigned width) noexcept
{
  std::uint32_t value = 0;
  for (unsigned i = 0; i < width; ++i)
    value |= std::uint32_t(bytes[i]) << (8 * i);
  return value;
}

std::int32_t read_signed(const std::uint8_t* bytes, unsigned width) noexcept
{
  const unsigned bits = 8 * width;
  std::int64_t value = read_unsigned(bytes, width);
  if (value & (std::int64_t{1} << (bits - 1)))
    value -= std::int64_t{1} << bits;
  return static_cast<std::int32_t>(value);
}

// Short floating literals contain three exponent and three fraction bits.
// Expand them directly in the specified storage format, without host FP.
void expand_literal(DecodedOperand& out, Format format,
                    std::uint8_t bits) noexcept
{
  switch (format) {
    case Format::FloatF:
    case Format::FloatD:
      out.value[0] = static_cast<std::uint8_t>(bits << 4);
      out.value[1] = 0x40 | (bits >> 4);
      break;
    case Format::FloatG:
      out.value[0] = bits << 1;
      out.value[1] = 0x40;
      break;
    case Format::FloatH:
      out.value[0] = bits >> 3;
      out.value[1] = 0x40;
      out.value[3] = (bits & 7) << 5;
      break;
    default:
      out.value[0] = bits;
      break;
  }
}

// Parse into a fresh operand. Keep all register-dependent work for execution,
// where earlier operands may already have updated the same registers.
DecodeStatus parse(OperandSpec spec, const std::uint8_t* bytes,
                   std::size_t size, std::uint32_t pc,
                   DecodedOperand& out) noexcept
{
  const unsigned width = byte_width(spec.format);
  if (!width || spec.access > Access::Branch)
    return DecodeStatus::ReservedMode;
  if (!bytes || !size) return DecodeStatus::Truncated;

  // Branch displacements have no mode byte, even if the first byte looks
  // like an index prefix or an inline constant.
  if (spec.access == Access::Branch) {
    if (width > 2) return DecodeStatus::ReservedMode;
    if (size < width) return DecodeStatus::Truncated;
    out.mode = Mode::Branch;
    out.length = static_cast<std::uint8_t>(width);
    out.displacement = read_signed(bytes, width);
    out.address = pc + width + static_cast<std::uint32_t>(out.displacement);
    return DecodeStatus::Ok;
  }

  std::uint8_t base = bytes[out.length++];
  if (base < 0x40) {
    if (spec.access != Access::Read) return DecodeStatus::ReservedMode;
    out.mode = Mode::Literal;
    expand_literal(out, spec.format, base);
    return DecodeStatus::Ok;
  }

  if (base < 0x50) {
    out.index = base & 15;
    if (out.index == pc_register) return DecodeStatus::ReservedMode;
    if (out.length == size) return DecodeStatus::Truncated;
    base = bytes[out.length++];
    // Indexed operands require a memory base and exactly one index.
    if (base < 0x60) return DecodeStatus::ReservedMode;
  }

  const unsigned mode = base >> 4;
  const std::uint8_t reg = base & 15;
  const auto* extension = bytes + out.length;
  const auto remaining = size - out.length;

  if (base == 0x8f) {
    if (out.index != no_register || spec.access == Access::Modify ||
        spec.access == Access::Write)
      return DecodeStatus::Unpredictable;
    if (remaining < width) return DecodeStatus::Truncated;
    out.mode = Mode::Immediate;
    out.address = pc + out.length;
    std::memcpy(out.value.data(), extension, width);
    out.length += static_cast<std::uint8_t>(width);
    return DecodeStatus::Ok;
  }
  if (base == 0x9f) {
    if (remaining < 4) return DecodeStatus::Truncated;
    out.mode = Mode::Absolute;
    out.address = read_unsigned(extension, 4);
    out.length += 4;
    return DecodeStatus::Ok;
  }

  if (mode >= 10) {
    const unsigned span = 1u << ((mode - 10) / 2);
    if (remaining < span) return DecodeStatus::Truncated;
    out.displacement = read_signed(extension, span);
    out.length += static_cast<std::uint8_t>(span);
    if (reg == pc_register) {
      // Relative to the end of this operand, even when more operands follow.
      out.mode = (mode & 1) ? Mode::RelativeDeferred : Mode::Relative;
      out.address = pc + out.length +
                    static_cast<std::uint32_t>(out.displacement);
    } else {
      out.mode = (mode & 1) ? Mode::DisplacementDeferred : Mode::Displacement;
      out.reg = reg;
    }
    return DecodeStatus::Ok;
  }

  if (mode == 5 && spec.access == Access::Address)
    return DecodeStatus::ReservedMode; // A field base may be a register.
  if (reg == pc_register || (mode >= 7 && reg == out.index))
    return DecodeStatus::Unpredictable;

  out.reg = reg;
  switch (mode) {
    case 5:
      // A multi-register value cannot include the program counter.
      if (reg + (width + 3) / 4 > pc_register)
        return DecodeStatus::Unpredictable;
      out.mode = Mode::Register;
      break;
    case 6:
      out.mode = Mode::RegisterDeferred;
      break;
    case 7:
      out.mode = Mode::AutoDecrement;
      out.register_delta = -static_cast<std::int8_t>(width);
      break;
    case 8:
      out.mode = Mode::AutoIncrement;
      out.register_delta = static_cast<std::int8_t>(width);
      break;
    case 9:
      out.mode = Mode::AutoIncrementDeferred;
      out.register_delta = 4; // Advance past the pointer for every width.
      break;
    default:
      return DecodeStatus::ReservedMode;
  }
  return DecodeStatus::Ok;
}

} // namespace

DecodeStatus decode_operand(OperandSpec spec, const std::uint8_t* bytes,
                            std::size_t size, std::uint32_t pc,
                            DecodedOperand& result) noexcept
{
  DecodedOperand operand;
  const auto status = parse(spec, bytes, size, pc, operand);
  if (status == DecodeStatus::Ok) result = operand;
  return status;
}

DecodeStatus decode_instruction(const std::uint8_t* bytes, std::size_t size,
                                std::uint32_t pc,
                                DecodedInstruction& result) noexcept
{
  if (!bytes || !size) return DecodeStatus::Truncated;
  DecodedInstruction ins;
  ins.code = bytes[0];
  ins.length = 1;
  if (ins.code == extension_prefix) {
    if (size < 2) return DecodeStatus::Truncated;
    ins.code = static_cast<std::uint16_t>(ins.code | (bytes[1] << 8));
    ++ins.length;
  }

  const auto& desc = lookup_opcode(ins.code);
  if (desc.operation == Operation::Reserved)
    return DecodeStatus::ReservedOpcode;
  ins.descriptor = &desc;
  ins.next_pc = pc + static_cast<std::uint32_t>(ins.length);
  for (unsigned i = 0; i < desc.count; ++i) {
    auto& operand = ins.operands[i];
    const auto status = parse(desc.operands[i], bytes + ins.length,
                              size - ins.length, ins.next_pc, operand);
    if (status != DecodeStatus::Ok) return status;
    // Inline data may supply a list address, but never a control target.
    if (operand.mode == Mode::Immediate && i + 1 == desc.count &&
        (desc.operation == Operation::Jump ||
         desc.operation == Operation::JumpSubroutine ||
         desc.operation == Operation::CallList ||
         desc.operation == Operation::CallStack))
      return DecodeStatus::Unpredictable;
    ins.length += operand.length;
    ins.next_pc += operand.length;
  }
  result = ins;
  return DecodeStatus::Ok;
}

} // namespace compat
