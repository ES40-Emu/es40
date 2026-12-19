/* ES40 emulator -- compatibility instruction formats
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
#ifndef ES40_COMPAT_OPCODE_H
#define ES40_COMPAT_OPCODE_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace compat {

// The operand format determines both the storage width and literal encoding.
enum class Format : std::uint8_t {
  Byte, Word, Long, Quad, Octa, FloatF, FloatD, FloatG, FloatH
};

constexpr unsigned byte_width(Format format) noexcept
{
  switch (format) {
    case Format::Byte: return 1;
    case Format::Word: return 2;
    case Format::Long: case Format::FloatF: return 4;
    case Format::Quad: case Format::FloatD: case Format::FloatG: return 8;
    case Format::Octa: case Format::FloatH: return 16;
  }
  return 0;
}

enum class Access : std::uint8_t {
  Read, Write, Modify, Address, Field, Branch
};

struct OperandSpec {
  Access access;
  Format format;
};

// Operations share operand layouts across widths and arithmetic formats.
enum class Operation : std::uint8_t {
  Reserved, Stop, NoOperation, ResumeException, Breakpoint, ReturnProcedure,
  ReturnSubroutine, LoadContext, SaveContext, CustomerFault,
  Transfer, Compare, Clear, Test, Negate, Complement, Convert, ConvertRounded,
  ZeroExtend, TransferAddress, PushAddress, Push, PopRegisters, PushRegisters,
  Add, Subtract, Multiply, Divide, Increment, Decrement, AddWithCarry,
  SubtractWithBorrow, AddInterlocked, MultiplyExtended, DivideExtended,
  MultiplyAndSplit, Polynomial, ShiftArithmetic, Rotate, SetBits, ClearBits,
  ToggleBits, TestBits, ScaleIndex, Checksum, ProbeRead, ProbeWrite,
  SetStatus, ClearStatus, ReadStatus, ReadControl, WriteControl, ChangeMode,
  Branch, BranchSubroutine, Jump, JumpSubroutine, CallList, CallStack,
  Select, AddAndBranch, IncrementAndBranch, DecrementAndBranch,
  BranchBit, SetBitAndBranch, ClearBitAndBranch, InterlockBitAndBranch,
  BranchLowBit, FindSet, FindClear, CompareSignedField, CompareUnsignedField,
  ExtractSigned, ExtractUnsigned, InsertField,
  InsertQueue, RemoveQueue, InsertHead, InsertTail, RemoveHead, RemoveTail,
  CopyString, CompareString, ScanWhileClear, ScanWhileSet, TranslateString,
  TranslateUntil, MatchString, FindByte, SkipByte,
  AddPacked, SubtractPacked, MultiplyPacked, DividePacked, CopyPacked,
  ComparePacked, PackedToLeading, LeadingToPacked, PackedToTrailing,
  TrailingToPacked, PackedToInteger, IntegerToPacked, EditPacked, ShiftPacked
};

enum class Condition : std::uint8_t {
  Always, NotEqual, Equal, Greater, LessEqual, GreaterEqual, Less,
  UnsignedGreater, UnsignedLessEqual, OverflowClear, OverflowSet,
  CarryClear, CarrySet, BitSet, BitClear
};

inline constexpr std::size_t max_operands = 6;

struct Opcode {
  Operation operation = Operation::Reserved;
  std::uint8_t count = 0;
  std::array<OperandSpec, max_operands> operands{};
  Condition condition = Condition::Always;
};

// The first byte occupies bits 7:0. Only the extension page has a second byte.
// Returned descriptors are immutable and have static lifetime.
inline constexpr std::uint8_t extension_prefix = 0xfd;
const Opcode& lookup_opcode(std::uint16_t code) noexcept;

} // namespace compat

#endif
