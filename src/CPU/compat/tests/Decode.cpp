/* ES40 emulator -- compatibility instruction decoder tests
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
// Standalone C++17 test. Link with ../Opcode.cpp and ../Operand.cpp.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../Operand.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <initializer_list>

using namespace compat;
using Bytes = std::initializer_list<std::uint8_t>;

static void reject(const std::uint8_t* bytes, std::size_t size,
                   DecodeStatus why)
{
  DecodedInstruction result{};
  result.code = 0x1234;
  result.length = 42;
  result.operands[0].reg = 7;
  assert(decode_instruction(bytes, size, 0, result) == why);
  assert(result.code == 0x1234 && result.length == 42);
  assert(result.operands[0].reg == 7);
}

static DecodedInstruction decode(const std::uint8_t* bytes, std::size_t size,
                                 std::uint32_t pc)
{
  for (std::size_t n = 0; n < size; ++n)
    reject(bytes, n, DecodeStatus::Truncated);
  DecodedInstruction result{};
  assert(decode_instruction(bytes, size, pc, result) == DecodeStatus::Ok);
  assert(result.length == size && result.next_pc == pc + std::uint32_t(size));
  return result;
}

static DecodedInstruction decode(Bytes bytes, std::uint32_t pc = 0x1000)
{
  return decode(bytes.begin(), bytes.size(), pc);
}

static void check_table()
{
  const auto& transfer = lookup_opcode(0xd0);
  assert(transfer.operation == Operation::Transfer && transfer.count == 2);
  assert(transfer.operands[0].access == Access::Read);
  assert(transfer.operands[0].format == Format::Long);
  assert(transfer.operands[1].access == Access::Write);
  assert(lookup_opcode(0xc0).operation == Operation::Add);
  assert(lookup_opcode(0xc0).operands[1].access == Access::Modify);
  assert(lookup_opcode(0xc1).operands[2].access == Access::Write);
  assert(lookup_opcode(0x0a).count == 6);
  assert(lookup_opcode(0x12).condition == Condition::NotEqual);
  assert(lookup_opcode(0xfc).operation == Operation::CustomerFault);

  // Exercise each entry with register-deferred operands and raw branch bytes.
  for (unsigned page = 0; page < 2; ++page) {
    unsigned defined = 0;
    for (unsigned byte = 0; byte < 256; ++byte) {
      if (!page && byte == 0xfd) continue;
      std::array<std::uint8_t, 2 + 2 * max_operands> bytes;
      bytes.fill(0x60);
      std::size_t n = 0;
      if (page) bytes[n++] = 0xfd;
      bytes[n++] = std::uint8_t(byte);
      const auto code = std::uint16_t(page ? (byte << 8) | 0xfd : byte);
      const auto& op = lookup_opcode(code);
      if (op.operation == Operation::Reserved) {
        reject(bytes.data(), n, DecodeStatus::ReservedOpcode);
        continue;
      }
      ++defined;
      assert(op.count <= op.operands.size());
      for (unsigned i = 0; i < op.count; ++i) {
        const auto& spec = op.operands[i];
        ++n;
        if (spec.access == Access::Branch && spec.format == Format::Word) ++n;
      }
      const auto result = decode(bytes.data(), n, 0);
      assert(result.code == code && result.descriptor == &op);
    }
    assert(defined == (page ? 56u : 248u));
  }
}

static void check_operand()
{
  const OperandSpec source{Access::Read, Format::Octa};
  DecodedOperand out;
  out.reg = 7;
  const std::uint8_t indexed[] = {0x42, 0x91};
  assert(decode_operand(source, indexed, 1, 0, out) == DecodeStatus::Truncated);
  assert(out.reg == 7 && out.index == no_register);
  assert(decode_operand(source, indexed, 2, 0, out) == DecodeStatus::Ok);
  assert(out.mode == Mode::AutoIncrementDeferred && out.length == 2);
  assert(out.index == 2 && out.reg == 1 && out.register_delta == 4);

  const std::uint8_t displacement[] = {0xff, 0, 0, 0, 0x80};
  assert(decode_operand(source, displacement, 5, 0x7ffffffc, out) ==
         DecodeStatus::Ok);
  assert(out.mode == Mode::RelativeDeferred && out.address == 1);
  assert(out.displacement == INT32_MIN && out.index == no_register);

  const std::uint8_t stack[] = {0x7e, 0x8e};
  assert(decode_operand(source, stack, 2, 0, out) == DecodeStatus::Ok);
  assert(out.length == 1 && out.register_delta == -16);
  assert(decode_operand({Access::Write, Format::Byte}, stack + 1, 1, 0, out)
         == DecodeStatus::Ok);
  assert(out.register_delta == 1);
}

int main()
{
  check_table();
  check_operand();
  reject(nullptr, 0, DecodeStatus::Truncated);
  reject(nullptr, 1, DecodeStatus::Truncated);
  const auto literal = decode({0xd0, 0x3f, 0x53});
  assert(literal.operands[0].mode == Mode::Literal);
  assert(literal.operands[0].value[0] == 63);
  assert(literal.operands[0].value[1] == 0);
  assert(literal.operands[1].mode == Mode::Register);
  assert(literal.operands[1].reg == 3 && literal.operands[1].index == 0xff);

  // The same short literal has different fraction positions in each format.
  const auto f = decode({0x50, 0x09, 0x50}).operands[0].value;
  const auto g = decode({0xfd, 0x50, 0x09, 0x50}).operands[0].value;
  const auto h = decode({0xfd, 0x70, 0x09, 0x50}).operands[0].value;
  assert(f[0] == 0x90 && f[1] == 0x40);
  assert(decode({0x70, 0x09, 0x50}).operands[0].value == f);
  assert(g[0] == 0x12 && g[1] == 0x40);
  assert(h[0] == 1 && h[1] == 0x40 && h[2] == 0 && h[3] == 0x20);
  const auto wide = decode({0xfd, 0x7d, 0x8f, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,
                            10, 11, 12, 13, 14, 15, 0x50}).operands[0];
  assert(wide.mode == Mode::Immediate);
  for (unsigned i = 0; i < 16; ++i) assert(wide.value[i] == i);

  // The PC base is the end of the displacement, before the next operand.
  const auto relative = decode({0xd0, 0xaf, 0xfe, 0x53}).operands[0];
  assert(relative.mode == Mode::Relative && relative.address == 0x1001);
  const auto branch = decode({0x31, 0xfc, 0xff}, 0).operands[0];
  assert(branch.mode == Mode::Branch && branch.address == 0xffffffffu);
  const auto field = decode({0xe0, 0, 0x50, 0xfe});
  assert(field.operands[1].mode == Mode::Register);
  assert(field.operands[2].address == 0x1002);

  const auto pair = decode({0xd0, 0x8e, 0x7e});
  assert(pair.operands[0].mode == Mode::AutoIncrement);
  assert(pair.operands[1].mode == Mode::AutoDecrement);
  const auto indexed = decode({0xd0, 0x41, 0xd2, 0, 0x80, 0x53}).operands[0];
  assert(indexed.mode == Mode::DisplacementDeferred && indexed.index == 1);
  assert(indexed.reg == 2 && indexed.displacement == -32768);
  const auto absolute =
    decode({0xd0, 0x43, 0x9f, 1, 2, 3, 4, 0x50}).operands[0];
  assert(absolute.mode == Mode::Absolute && absolute.index == 3);
  assert(absolute.address == 0x04030201);

  const auto list = decode({0xfa, 0x8f, 0, 0x60});
  assert(list.operands[0].address == 0x1002);
  const std::uint8_t table[] = {0x8f, 1, 2, 3, 0xff, 0xff};
  DecodedInstruction selection;
  assert(decode_instruction(table, sizeof table, 0, selection) ==
         DecodeStatus::Ok);
  assert(selection.length == 4 && selection.next_pc == 4);

  const auto invalid = [](Bytes bytes, DecodeStatus why) {
    reject(bytes.begin(), bytes.size(), why);
  };
  invalid({0x9e, 0x50, 0x51}, DecodeStatus::ReservedMode);
  invalid({0xd0, 0x50, 0x01}, DecodeStatus::ReservedMode);
  invalid({0xd0, 0x4f, 0x60, 0x50}, DecodeStatus::ReservedMode);
  invalid({0xd0, 0x41, 0x42, 0x60, 0x50}, DecodeStatus::ReservedMode);
  invalid({0xd0, 0x41, 0x52, 0x50}, DecodeStatus::ReservedMode);
  invalid({0xd0, 0x41, 0x81, 0x50}, DecodeStatus::Unpredictable);
  invalid({0xd0, 0x41, 0x8f, 1, 2, 3, 4, 0x50}, DecodeStatus::Unpredictable);
  invalid({0x7d, 0x5e, 0x50}, DecodeStatus::Unpredictable);
  invalid({0xfd, 0x7d, 0x5c, 0x50}, DecodeStatus::Unpredictable);
  invalid({0x90, 0x50, 0x8f, 1}, DecodeStatus::Unpredictable);
  invalid({0x16, 0x8f, 0}, DecodeStatus::Unpredictable);
  invalid({0x17, 0x8f, 0}, DecodeStatus::Unpredictable);
  invalid({0xfa, 0x60, 0x8f, 0}, DecodeStatus::Unpredictable);
  invalid({0xfb, 0x00, 0x8f, 0}, DecodeStatus::Unpredictable);
}
