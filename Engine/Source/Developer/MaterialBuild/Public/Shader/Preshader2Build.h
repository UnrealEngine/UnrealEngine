// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Preshader2Build.h: Non-runtime Preshader2 bytecode emission and printing.
=============================================================================*/

#pragma once

#include "Shader/Preshader2.h"

#define UE_API MATERIALBUILD_API

namespace UE::Preshader2
{

#if WITH_EDITORONLY_DATA
struct FPrintParameterInfo
{
	FScriptName Name;
	uint16 Offset;
	uint16 ComponentCount;
	bool bDouble;
	bool bPackedBool = false;		// Offset is a packed bit offset (word * 32 + bit) rather than a word offset
};

// Each Preshader instruction is printed on its own line to the output array.  ParameterMap is an optional list of parameter offsets and sizes to improve readability.
UE_API void Print(const UE::Shader::FPreshaderData& Preshader, TConstArrayView<FPrintParameterInfo> ParameterInfos, TArray<FString>& OutInstructions);

UE_API const TCHAR* GetOpcodeName(EPreshader2Opcode Opcode);
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
// Preshader2 uses buffer offsets specified in 4-byte words.  Operations on Double types must use even aligned word offsets, so the 8-byte type ends up aligned.

// "DestType" only applies to the Cast op.  Reuse option uses the result offset of the previous instruction for both ResultOffset and AOffset, but some opcodes
// may not support this, so a valid ResultOffset and AOffset should still be specified.
UE_API void EmitUnaryOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, bool bReuse = false, EPreshader2Type DestType = EPreshader2Type::Float);

// Binary ops support either or both operands being scalars instead of vectors.
UE_API void EmitBinaryOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse = false);

// Similar to above, but second argument is a constant inlined into the bytecode.  Note that "custom" binary opcodes (ones in the numeric range BinaryCustom to BinaryLast)
// don't work with this function.  Currently this includes Cross and Dot opcodes.  Returns size of the constant data that was emitted.
UE_API int32 EmitBinaryConstOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, const void* BData, bool bAScalar, bool bBScalar, bool bReuse = false, bool bSwapped = false);

// Loads an inlined constant to the given ResultOffset.
UE_API void EmitConstantOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, const void* Data);

// SourceOffsets contains the offsets of individual components to be moved.  If any are adjacent, the moves can be combined.  EmitMoveOpForFixup
// below must be used instead if PreshaderData.bPreFixup is true.
UE_API void EmitMoveOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint16 ResultOffset, TConstArrayView<uint16> SourceOffsets);

// When using FixupAndCompress (where unique "registers" are defined for intermediates, and later remapped to offsets), a different version of the move op must be
// emitted, as register indices by themselves don't allow for selection of which components in those registers are being moved.  A separate array of component
// indices is provided, and it is stored in a less compressed format than the normal move op.  Requires PreshaderData.bPreFixup to be true.
UE_API void EmitMoveOpForFixup(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint16 ResultRegister, uint8 ResultComponent, TConstArrayView<uint16> Registers, TConstArrayView<uint8> Components);

// Bool values are represented as integer 0 or 1 predicates in temporaries, one word per component.  Uniform parameters and GPU visible
// outputs instead use packed bits, with an N component vector occupying N consecutive bits of a single word.  Packed locations are
// specified as bit offsets (word * 32 + bit) rather than word offsets.

// Logical ops (Not, And, Or) on predicates.  Not ignores BOffset and bBScalar.  With canonical 0 / 1 inputs, Not is XOR with one,
// while And / Or are bitwise.
UE_API void EmitLogicalOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse = false);

// Comparison ops (LessThan through NotEqual).  Type specifies the input type, the result is always an integer predicate.  Floating point
// comparisons follow IEEE semantics, so any comparison involving NaN is false, except NotEqual, which is true.
UE_API void EmitCompareOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse = false);

// Result = Condition != 0 ? A : B, per component, copying the selected bits exactly.  The condition is an integer predicate, while Type
// applies to A, B, and the result (Integer for bools).  Any of the three inputs may be a scalar.
UE_API void EmitSelectOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 ConditionOffset, uint16 AOffset, uint16 BOffset, bool bConditionScalar, bool bAScalar, bool bBScalar, bool bReuse = false);

// Converts packed bits to predicates.  The bits must not straddle a word boundary.
UE_API void EmitUnpackBoolOp(UE::Shader::FPreshaderData& PreshaderData, uint8 Dimension, uint16 ResultOffset, uint16 PackedBitOffset);

// Writes predicates to packed bits, preserving all other bits of the destination word.  The bits must not straddle a word boundary.
UE_API void EmitPackBoolOp(UE::Shader::FPreshaderData& PreshaderData, uint8 Dimension, uint16 PackedBitOffset, uint16 SourceOffset);

// Fix up offsets and compress opcodes.  Useful for initially emitting opcodes with unique "registers" per intermediate, then once register lifetimes and usages
// are known (after analyzing the whole tree), go back and remap registers and compress opcodes where in-place or reused destination execution is possible.  When
// using this function, in-place and reuse variations of opcodes are not supported!  These won't be possible if each intermediate is unique.  PreshaderOut should
// be a different empty buffer than PreshaderIn.
UE_API void FixupAndCompress(UE::Shader::FPreshaderData& PreshaderOut, const UE::Shader::FPreshaderData& PreshaderIn, TConstArrayView<uint16> Remap);
#endif // WITH_EDITOR

} // namespace UE::Preshader2

#undef UE_API
