/* ES40 emulator -- compatibility opcode descriptors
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
#include "Opcode.h"

namespace compat {
namespace {

using Op = Operation;
using Page = std::array<Opcode, 256>;

constexpr OperandSpec read(Format f)    { return {Access::Read, f}; }
constexpr OperandSpec write(Format f)   { return {Access::Write, f}; }
constexpr OperandSpec modify(Format f)  { return {Access::Modify, f}; }
constexpr OperandSpec address(Format f) { return {Access::Address, f}; }

constexpr auto byte = read(Format::Byte);
constexpr auto word = read(Format::Word);
constexpr auto longword = read(Format::Long);
constexpr auto quad = read(Format::Quad);
constexpr auto out_long = write(Format::Long);
constexpr auto out_quad = write(Format::Quad);
constexpr auto inout_long = modify(Format::Long);
constexpr auto pointer = address(Format::Byte);
constexpr auto queue = address(Format::Quad);
constexpr OperandSpec field{Access::Field, Format::Byte};
constexpr OperandSpec short_branch{Access::Branch, Format::Byte};
constexpr OperandSpec long_branch{Access::Branch, Format::Word};

template<typename... Args>
constexpr Opcode describe(Op operation, Args... args)
{
  static_assert(sizeof...(args) <= max_operands);
  return {operation, sizeof...(args), {args...}};
}

template<typename... Args>
constexpr Opcode conditional(Op operation, Condition condition, Args... args)
{
  auto entry = describe(operation, args...);
  entry.condition = condition;
  return entry;
}

constexpr Opcode convert(Format from, Format to)
{
  return describe(Op::Convert, read(from), write(to));
}

constexpr Opcode packed_binary(Op op)
{
  // Both inputs and the destination have separate lengths and addresses.
  return describe(op, word, pointer, word, pointer, word, pointer);
}

constexpr Opcode bit_branch(Op op, Condition test)
{
  return conditional(op, test, longword, field, short_branch);
}

// Each arithmetic pair has an in-place form and a separate destination.
constexpr void pair(Page& page, unsigned base, Op op, Format f)
{
  page[base] = describe(op, read(f), modify(f));
  page[base + 1] = describe(op, read(f), read(f), write(f));
}

constexpr void arithmetic(Page& page, unsigned base, Format f)
{
  pair(page, base, Op::Add, f);
  pair(page, base + 2, Op::Subtract, f);
  pair(page, base + 4, Op::Multiply, f);
  pair(page, base + 6, Op::Divide, f);
}

constexpr void integer(Page& page, unsigned base, Format f)
{
  arithmetic(page, base, f);
  pair(page, base + 0x08, Op::SetBits, f);
  pair(page, base + 0x0a, Op::ClearBits, f);
  pair(page, base + 0x0c, Op::ToggleBits, f);
  page[base + 0x0e] = describe(Op::Negate, read(f), write(f));
  // The selection table following these operands is runtime data.
  page[base + 0x0f] = describe(Op::Select, read(f), read(f), read(f));
  page[base + 0x10] = describe(Op::Transfer, read(f), write(f));
  page[base + 0x11] = describe(Op::Compare, read(f), read(f));
  page[base + 0x12] = describe(Op::Complement, read(f), write(f));
  page[base + 0x13] = describe(Op::TestBits, read(f), read(f));
  page[base + 0x14] = describe(Op::Clear, write(f));
  page[base + 0x15] = describe(Op::Test, read(f));
  page[base + 0x16] = describe(Op::Increment, modify(f));
  page[base + 0x17] = describe(Op::Decrement, modify(f));
}

constexpr Opcode loop(Format f)
{
  return describe(Op::AddAndBranch, read(f), read(f), modify(f), long_branch);
}

constexpr void floating(Page& page, unsigned base, Format f, Format other,
                        OperandSpec extension)
{
  arithmetic(page, base, f);
  page[base + 0x08] = convert(f, Format::Byte);
  page[base + 0x09] = convert(f, Format::Word);
  page[base + 0x0a] = convert(f, Format::Long);
  page[base + 0x0b] = describe(Op::ConvertRounded, read(f), out_long);
  page[base + 0x0c] = convert(Format::Byte, f);
  page[base + 0x0d] = convert(Format::Word, f);
  page[base + 0x0e] = convert(Format::Long, f);
  page[base + 0x0f] = loop(f);
  page[base + 0x10] = describe(Op::Transfer, read(f), write(f));
  page[base + 0x11] = describe(Op::Compare, read(f), read(f));
  page[base + 0x12] = describe(Op::Negate, read(f), write(f));
  page[base + 0x13] = describe(Op::Test, read(f));
  page[base + 0x14] = describe(Op::MultiplyAndSplit, read(f), extension,
                               read(f), out_long, write(f));
  page[base + 0x15] = describe(Op::Polynomial, read(f), word, pointer);
  page[base + 0x16] = convert(f, other);
}

constexpr void addresses(Page& page, unsigned base, Format f)
{
  page[base] = describe(Op::TransferAddress, address(f), out_long);
  page[base + 1] = describe(Op::PushAddress, address(f));
}

constexpr void wide_data(Page& page, Format f)
{
  page[0x7c] = describe(Op::Clear, write(f));
  page[0x7d] = describe(Op::Transfer, read(f), write(f));
  addresses(page, 0x7e, f);
}

// Scalar formats only. Include software-assisted operations so operand
// boundaries can be determined independently of execution support.
constexpr Page primary_page()
{
  Page p{};
  p[0x00] = describe(Op::Stop);
  p[0x01] = describe(Op::NoOperation);
  p[0x02] = describe(Op::ResumeException);
  p[0x03] = describe(Op::Breakpoint);
  p[0x04] = describe(Op::ReturnProcedure);
  p[0x05] = describe(Op::ReturnSubroutine);
  p[0x06] = describe(Op::LoadContext);
  p[0x07] = describe(Op::SaveContext);
  p[0x08] = describe(Op::PackedToLeading, word, pointer, word, pointer);
  p[0x09] = describe(Op::LeadingToPacked, word, pointer, word, pointer);
  p[0x0a] = describe(Op::ScaleIndex, longword, longword, longword,
                     longword, longword, out_long);
  p[0x0b] = describe(Op::Checksum, pointer, longword, word, pointer);
  p[0x0c] = describe(Op::ProbeRead, byte, word, pointer);
  p[0x0d] = describe(Op::ProbeWrite, byte, word, pointer);
  p[0x0e] = describe(Op::InsertQueue, pointer, pointer);
  p[0x0f] = describe(Op::RemoveQueue, pointer, out_long);

  p[0x10] = describe(Op::BranchSubroutine, short_branch);
  p[0x11] = describe(Op::Branch, short_branch);
  p[0x12] = conditional(Op::Branch, Condition::NotEqual, short_branch);
  p[0x13] = conditional(Op::Branch, Condition::Equal, short_branch);
  p[0x14] = conditional(Op::Branch, Condition::Greater, short_branch);
  p[0x15] = conditional(Op::Branch, Condition::LessEqual, short_branch);
  p[0x16] = describe(Op::JumpSubroutine, pointer);
  p[0x17] = describe(Op::Jump, pointer);
  p[0x18] = conditional(Op::Branch, Condition::GreaterEqual, short_branch);
  p[0x19] = conditional(Op::Branch, Condition::Less, short_branch);
  p[0x1a] = conditional(Op::Branch, Condition::UnsignedGreater, short_branch);
  p[0x1b] = conditional(Op::Branch, Condition::UnsignedLessEqual, short_branch);
  p[0x1c] = conditional(Op::Branch, Condition::OverflowClear, short_branch);
  p[0x1d] = conditional(Op::Branch, Condition::OverflowSet, short_branch);
  p[0x1e] = conditional(Op::Branch, Condition::CarryClear, short_branch);
  p[0x1f] = conditional(Op::Branch, Condition::CarrySet, short_branch);

  p[0x20] = describe(Op::AddPacked, word, pointer, word, pointer);
  p[0x21] = packed_binary(Op::AddPacked);
  p[0x22] = describe(Op::SubtractPacked, word, pointer, word, pointer);
  p[0x23] = packed_binary(Op::SubtractPacked);
  p[0x24] = describe(Op::PackedToTrailing, word, pointer, pointer,
                     word, pointer);
  p[0x25] = packed_binary(Op::MultiplyPacked);
  p[0x26] = describe(Op::TrailingToPacked, word, pointer, pointer,
                     word, pointer);
  p[0x27] = packed_binary(Op::DividePacked);
  p[0x28] = describe(Op::CopyString, word, pointer, pointer);
  p[0x29] = describe(Op::CompareString, word, pointer, pointer);
  p[0x2a] = describe(Op::ScanWhileClear, word, pointer, pointer, byte);
  p[0x2b] = describe(Op::ScanWhileSet, word, pointer, pointer, byte);
  p[0x2c] = describe(Op::CopyString, word, pointer, byte, word, pointer);
  p[0x2d] = describe(Op::CompareString, word, pointer, byte, word, pointer);
  p[0x2e] = describe(Op::TranslateString, word, pointer, byte, pointer,
                     word, pointer);
  p[0x2f] = describe(Op::TranslateUntil, word, pointer, byte, pointer,
                     word, pointer);

  p[0x30] = describe(Op::BranchSubroutine, long_branch);
  p[0x31] = describe(Op::Branch, long_branch);
  p[0x32] = convert(Format::Word, Format::Long);
  p[0x33] = convert(Format::Word, Format::Byte);
  p[0x34] = describe(Op::CopyPacked, word, pointer, pointer);
  p[0x35] = describe(Op::ComparePacked, word, pointer, pointer);
  p[0x36] = describe(Op::PackedToInteger, word, pointer, out_long);
  p[0x37] = describe(Op::ComparePacked, word, pointer, word, pointer);
  p[0x38] = describe(Op::EditPacked, word, pointer, pointer, pointer);
  p[0x39] = describe(Op::MatchString, word, pointer, word, pointer);
  p[0x3a] = describe(Op::FindByte, byte, word, pointer);
  p[0x3b] = describe(Op::SkipByte, byte, word, pointer);
  p[0x3c] = describe(Op::ZeroExtend, word, out_long);
  p[0x3d] = loop(Format::Word);
  addresses(p, 0x3e, Format::Word);

  floating(p, 0x40, Format::FloatF, Format::FloatD, byte);
  p[0x58] = describe(Op::AddInterlocked, word, modify(Format::Word));
  p[0x5c] = describe(Op::InsertHead, pointer, queue);
  p[0x5d] = describe(Op::InsertTail, pointer, queue);
  p[0x5e] = describe(Op::RemoveHead, queue, out_long);
  p[0x5f] = describe(Op::RemoveTail, queue, out_long);

  floating(p, 0x60, Format::FloatD, Format::FloatF, byte);
  p[0x78] = describe(Op::ShiftArithmetic, byte, longword, out_long);
  p[0x79] = describe(Op::ShiftArithmetic, byte, quad, out_quad);
  p[0x7a] = describe(Op::MultiplyExtended, longword, longword, longword,
                     out_quad);
  p[0x7b] = describe(Op::DivideExtended, longword, quad, out_long, out_long);
  wide_data(p, Format::Quad);

  integer(p, 0x80, Format::Byte);
  p[0x98] = convert(Format::Byte, Format::Long);
  p[0x99] = convert(Format::Byte, Format::Word);
  p[0x9a] = describe(Op::ZeroExtend, byte, out_long);
  p[0x9b] = describe(Op::ZeroExtend, byte, write(Format::Word));
  p[0x9c] = describe(Op::Rotate, byte, longword, out_long);
  p[0x9d] = loop(Format::Byte);
  addresses(p, 0x9e, Format::Byte);

  integer(p, 0xa0, Format::Word);
  p[0xb8] = describe(Op::SetStatus, word);
  p[0xb9] = describe(Op::ClearStatus, word);
  p[0xba] = describe(Op::PopRegisters, word);
  p[0xbb] = describe(Op::PushRegisters, word);
  // The low two bits select the target privilege level.
  for (unsigned i = 0xbc; i <= 0xbf; ++i)
    p[i] = describe(Op::ChangeMode, word);

  integer(p, 0xc0, Format::Long);
  p[0xd8] = describe(Op::AddWithCarry, longword, inout_long);
  p[0xd9] = describe(Op::SubtractWithBorrow, longword, inout_long);
  p[0xda] = describe(Op::WriteControl, longword, longword);
  p[0xdb] = describe(Op::ReadControl, longword, out_long);
  p[0xdc] = describe(Op::ReadStatus, out_long);
  p[0xdd] = describe(Op::Push, longword);
  addresses(p, 0xde, Format::Long);

  for (unsigned i = 0; i < 2; ++i) {
    const auto test = i == 0 ? Condition::BitSet : Condition::BitClear;
    p[0xe0 + i] = bit_branch(Op::BranchBit, test);
    p[0xe2 + i] = bit_branch(Op::SetBitAndBranch, test);
    p[0xe4 + i] = bit_branch(Op::ClearBitAndBranch, test);
    p[0xe6 + i] = bit_branch(Op::InterlockBitAndBranch, test);
    p[0xe8 + i] = conditional(Op::BranchLowBit, test, longword, short_branch);
  }
  p[0xea] = describe(Op::FindSet, longword, byte, field, out_long);
  p[0xeb] = describe(Op::FindClear, longword, byte, field, out_long);
  p[0xec] = describe(Op::CompareSignedField, longword, byte, field, longword);
  p[0xed] = describe(Op::CompareUnsignedField, longword, byte, field, longword);
  p[0xee] = describe(Op::ExtractSigned, longword, byte, field, out_long);
  p[0xef] = describe(Op::ExtractUnsigned, longword, byte, field, out_long);
  p[0xf0] = describe(Op::InsertField, longword, longword, byte, field);
  p[0xf1] = loop(Format::Long);
  p[0xf2] = conditional(Op::IncrementAndBranch, Condition::Less,
                        longword, inout_long, short_branch);
  p[0xf3] = conditional(Op::IncrementAndBranch, Condition::LessEqual,
                        longword, inout_long, short_branch);
  p[0xf4] = conditional(Op::DecrementAndBranch, Condition::GreaterEqual,
                        inout_long, short_branch);
  p[0xf5] = conditional(Op::DecrementAndBranch, Condition::Greater,
                        inout_long, short_branch);
  p[0xf6] = convert(Format::Long, Format::Byte);
  p[0xf7] = convert(Format::Long, Format::Word);
  p[0xf8] = describe(Op::ShiftPacked, byte, word, pointer, byte, word, pointer);
  p[0xf9] = describe(Op::IntegerToPacked, longword, word, pointer);
  p[0xfa] = describe(Op::CallList, pointer, pointer);
  p[0xfb] = describe(Op::CallStack, longword, pointer);
  p[0xfc] = describe(Op::CustomerFault);
  return p;
}

constexpr Page extension_page()
{
  Page p{};
  p[0x32] = convert(Format::FloatD, Format::FloatH);
  p[0x33] = convert(Format::FloatG, Format::FloatF);
  floating(p, 0x40, Format::FloatG, Format::FloatH, word);
  floating(p, 0x60, Format::FloatH, Format::FloatG, word);
  wide_data(p, Format::Octa);
  p[0x98] = convert(Format::FloatF, Format::FloatH);
  p[0x99] = convert(Format::FloatF, Format::FloatG);
  p[0xf6] = convert(Format::FloatH, Format::FloatF);
  p[0xf7] = convert(Format::FloatH, Format::FloatD);
  return p;
}

constexpr auto primary = primary_page();
constexpr auto extended = extension_page();
constexpr Opcode reserved{};

} // namespace

const Opcode& lookup_opcode(std::uint16_t code) noexcept
{
  if ((code & 0xff) == extension_prefix)
    return extended[code >> 8];
  return code <= 0xff ? primary[code] : reserved;
}

} // namespace compat
