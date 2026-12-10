// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shader/Preshader2Build.h"
#include "Shader/Preshader2Private.h"

#if WITH_EDITOR

namespace UE::Preshader2
{

static void AppendOffset(TMemoryImageArray<uint8>& Opcodes, uint16 Offset)
{
	Opcodes.Add((uint8)Offset);
	Opcodes.Add((uint8)(Offset >> 8));
}

// Appends an offset with the per component increment in the high bit, zero for scalars.
static void AppendOffsetAndInc(TMemoryImageArray<uint8>& Opcodes, uint16 Offset, bool bScalar)
{
	check(Offset < 0x8000);
	AppendOffset(Opcodes, Offset | (bScalar ? 0 : 1u << 15));
}

static int32 AppendImmediateConstant(TMemoryImageArray<uint8>& Opcodes, EPreshader2Type Type, uint8 Dimension, const void* Data)
{
	int32 TypeSize = Type == EPreshader2Type::Double ? 8 : 4;
	Opcodes.Append((const uint8*)Data, TypeSize * Dimension);
	return TypeSize * Dimension;
}

static void EnablePreshader2(UE::Shader::FPreshaderData& PreshaderData)
{
	if (!PreshaderData.bPreshader2)
	{
		// Make sure no one previously attempted to add non-preshader2 data to the array
		check(PreshaderData.Data.IsEmpty());

		PreshaderData.bPreshader2 = true;
	}
}

// Whether Op is the default variant of a standard unary op, which has three variants.
static bool IsStandardUnaryOp(EPreshader2Opcode Op)
{
	return Op == EPreshader2Opcode::UnaryUnclamped ||
		(Op >= EPreshader2Opcode::UnaryFirst && Op < EPreshader2Opcode::UnaryCustom && ((int32)Op - (int32)EPreshader2Opcode::UnaryFirst) % 3 == 0);
}

// Whether Op is the default variant of a commutative binary op, which has seven variants.
static bool IsCommutativeBinaryOp(EPreshader2Opcode Op)
{
	return Op >= EPreshader2Opcode::BinaryFirst && Op < EPreshader2Opcode::BinaryNonCommutative && ((int32)Op - (int32)EPreshader2Opcode::BinaryFirst) % 7 == 0;
}

static bool IsUnclampedBinaryOp(EPreshader2Opcode Op)
{
	return Op >= EPreshader2Opcode::BinaryUnclampedFirst && Op <= EPreshader2Opcode::BinaryUnclampedLast;
}

// Whether Op is the default variant of a non-commutative binary op, which has nine variants.
static bool IsNonCommutativeBinaryOp(EPreshader2Opcode Op)
{
	if (IsUnclampedBinaryOp(Op))
	{
		return ((int32)Op - (int32)EPreshader2Opcode::BinaryUnclampedFirst) % 9 == 0;
	}
	return Op >= EPreshader2Opcode::BinaryNonCommutative && Op < EPreshader2Opcode::BinaryCustom && ((int32)Op - (int32)EPreshader2Opcode::BinaryNonCommutative) % 9 == 0;
}

static bool BinaryOpSupportsInteger(EPreshader2Opcode Op)
{
	return Op < EPreshader2Opcode::BinaryNoInt || IsUnclampedBinaryOp(Op);
}

// "DestType" only matters for the Cast op.
void EmitUnaryOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, bool bReuse, EPreshader2Type DestType)
{
	EnablePreshader2(PreshaderData);

	// Make sure this is a Unary opcode, and isn't a variant.  The first opcode in each group of 3 is the default version of the opcode.
	// Also ensure integer types aren't used for opcodes that don't support integer, and LWC type is only supported for Cast.
	check(IsStandardUnaryOp(Op) || Op == EPreshader2Opcode::Length);
	check((Op < EPreshader2Opcode::UnaryNoInt || Type != EPreshader2Type::Integer));
	check(Type != EPreshader2Type::LWC);

	// Length of a single component "vector" is equivalent to Abs, just swap in that opcode.
	if (Op == EPreshader2Opcode::Length && Dimension == 1)
	{
		Op = EPreshader2Opcode::Abs;
	}

	if (Op == EPreshader2Opcode::Length)
	{
		PreshaderData.Data.Add((uint8)Op);
		AppendOffset(PreshaderData.Data, ResultOffset);
		AppendOffset(PreshaderData.Data, AOffset);
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6));
	}
	else if (bReuse)
	{
		if (Op == EPreshader2Opcode::Cast)
		{
			PreshaderData.Data.Add((uint8)Op + 2 + (uint8)DestType);	// Reuse previous result variant, with DestType embedded into opcode
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 2);						// Reuse previous result variant
		}
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op);							// Default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 1);						// In place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);

		if (Op == EPreshader2Opcode::Cast)
		{
			// Shouldn't emit a cast to the same type
			check(Type != DestType);
			PreshaderData.Data.Add((uint8)Dimension | ((uint8)Type << 6) | ((uint8)DestType << 4));
		}
		else
		{
			PreshaderData.Data.Add((uint8)Dimension | ((uint8)Type << 6));
		}
	}
}

void EmitBinaryOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse)
{
	EnablePreshader2(PreshaderData);

	// Make sure this is a Binary opcode, and isn't a variant.  The first opcode in each group of 7 or 9 is the default version of the opcode.
	// Also ensure integer types aren't used for opcodes that don't support integer, and LWC type is only supported for Cast.
	check(IsCommutativeBinaryOp(Op) || IsNonCommutativeBinaryOp(Op) || Op == EPreshader2Opcode::Cross || Op == EPreshader2Opcode::Dot);
	check(BinaryOpSupportsInteger(Op) || Type != EPreshader2Type::Integer);
	check(Type != EPreshader2Type::LWC);

	if (Op == EPreshader2Opcode::Dot || Op == EPreshader2Opcode::Cross)
	{
		// Cross only works with dimension 3.
		check(Op != EPreshader2Opcode::Cross || Dimension == 3);

		PreshaderData.Data.Add((uint8)Op);
		AppendOffset(PreshaderData.Data, ResultOffset);
		AppendOffset(PreshaderData.Data, AOffset);
		AppendOffset(PreshaderData.Data, BOffset);
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : (uint8)1 << 5) | (bBScalar ? 0 : (uint8)1 << 4));
	}
	else if (bReuse)
	{
		// Reuse previous result doesn't support scalar for the first argument, since the first argument's type is taken from the previous op.
		check(bAScalar == false);

		PreshaderData.Data.Add((uint8)Op + 2);										// Reuse previous result variant
		AppendOffset(PreshaderData.Data, BOffset | (bBScalar ? 0 : 1u << 15));		// Increment per component is zero for scalar
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op);										// Default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 1);									// In place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);
		AppendOffset(PreshaderData.Data, BOffset | (bBScalar ? 0 : 1u << 15));
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : 1u << 5));
	}
}

int32 EmitBinaryConstOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, const void* BData, bool bAScalar, bool bBScalar, bool bReuse, bool bSwapped)
{
	int32 ResultConstantSize;

	EnablePreshader2(PreshaderData);

	// Make sure this is a Binary opcode, and isn't a variant.  The first opcode in each group of 7 or 9 is the default version of the opcode.
	// Also ensure integer types aren't used for opcodes that don't support integer, and LWC type is only supported for Cast.
	check(IsCommutativeBinaryOp(Op) || IsNonCommutativeBinaryOp(Op));
	check(BinaryOpSupportsInteger(Op) || Type != EPreshader2Type::Integer);
	check(Type != EPreshader2Type::LWC);

	// Commutative ops don't include swap variations, so clear the swap flag if set.
	if (IsCommutativeBinaryOp(Op))
	{
		bSwapped = false;
	}

	if (bReuse)
	{
		// Reuse previous result doesn't support scalar for the first argument, since the first argument's type is taken from the previous op.
		check(bAScalar == false);

		if (bSwapped)
		{
			PreshaderData.Data.Add((uint8)Op + (bBScalar ? 8 : 7));					// Swapped const reuse previous variant, vector or scalar constant
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + (bBScalar ? 6 : 5));					// Const reuse previous variant, vector or scalar constant
		}
		ResultConstantSize = AppendImmediateConstant(PreshaderData.Data, Type, bBScalar ? 1 : Dimension, BData);
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op + 3);									// Const default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 4);									// Const in place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);

		// Emit an increment of zero for scalar, one for vector.
		PreshaderData.Data.Add((uint8)Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : 1u << 5) | (bBScalar ? 0 : 1u << 4) | (bSwapped ? 1u << 3 : 0));

		ResultConstantSize = AppendImmediateConstant(PreshaderData.Data, Type, bBScalar ? 1 : Dimension, BData);
	}

	return ResultConstantSize;
}

void EmitConstantOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, const void* Data)
{
	EnablePreshader2(PreshaderData);

	check(Dimension <= 4 && Dimension >= 1);
	check(Type != EPreshader2Type::LWC);

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::Constant);
	AppendOffset(PreshaderData.Data, ResultOffset);
	PreshaderData.Data.Add((uint8)Dimension | ((uint8)Type << 6));

	AppendImmediateConstant(PreshaderData.Data, Type, Dimension, Data);
}

// SourceOffsets contains the offsets of individual components to be moved.  If any are adjacent, the moves can be combined.
void EmitMoveOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint16 ResultOffset, TConstArrayView<uint16> SourceOffsets)
{
	EnablePreshader2(PreshaderData);
	check(!PreshaderData.bPreFixup);

	check(SourceOffsets.Num() <= 4 && SourceOffsets.Num() >= 1);
	check(Type != EPreshader2Type::LWC);

	int32 ElementSizeInWords = Type == EPreshader2Type::Double ? 2 : 1;

	// Validate offsets for double -- all offsets must be even!
	if (Type == EPreshader2Type::Double)
	{
		check((ResultOffset & 1) == 0);

		for (int32 Index = 0; Index < SourceOffsets.Num(); ++Index)
		{
			check((SourceOffsets[Index] & 1) == 0);
		}
	}

	// Move Sizes default to 1, so unused move sizes can have one subtracted and produce zero.
	uint8 MoveSizes[4] = { 1, 1, 1, 1 };
	uint16 MoveOffsets[4];
	uint8 MoveNum = 0;

	// Add first move
	MoveSizes[0] = 1;
	MoveOffsets[0] = SourceOffsets[0];
	MoveNum++;

	for (int32 Index = 1; Index < SourceOffsets.Num(); ++Index)
	{
		if (SourceOffsets[Index] == MoveOffsets[MoveNum - 1] + ElementSizeInWords * MoveSizes[MoveNum - 1])
		{
			// Add to existing move
			MoveSizes[MoveNum - 1]++;
		}
		else
		{
			// Start a new move
			MoveSizes[MoveNum] = 1;
			MoveOffsets[MoveNum] = SourceOffsets[Index];
			MoveNum++;
		}
	}

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::Move);

	// For compression, MoveNum and move sizes have one subtracted.  This allows the first and second move size to fit in 2 bits, and the
	// third move size (which can be 1 or 2 elements) to fit in 1 bit.  No fourth move size is required, as it can at most be 1 element.
	PreshaderData.Data.Add(((uint8)Type << 6) | (MoveNum - 1) | ((MoveSizes[0] - 1) << 2) | ((MoveSizes[1] - 1) << 4));

	AppendOffset(PreshaderData.Data, ResultOffset | ((MoveSizes[2] - 1u) << 15));

	for (int32 Index = 0; Index < MoveNum; ++Index)
	{
		AppendOffset(PreshaderData.Data, MoveOffsets[Index]);
	}
}

void EmitMoveOpForFixup(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint16 ResultRegister, uint8 ResultComponent, TConstArrayView<uint16> Registers, TConstArrayView<uint8> Components)
{
	EnablePreshader2(PreshaderData);
	check(PreshaderData.bPreFixup);

	check(Registers.Num() <= 4 && Registers.Num() >= 1 && Registers.Num() == Components.Num());
	check(Type != EPreshader2Type::LWC);

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::MoveForFixup);
	PreshaderData.Data.Add(((uint8)Type << 6) | Registers.Num());

	AppendOffset(PreshaderData.Data, ResultRegister);
	PreshaderData.Data.Add(ResultComponent);

	for (int32 Index = 0; Index < Registers.Num(); ++Index)
	{
		AppendOffset(PreshaderData.Data, Registers[Index]);
	}
	PreshaderData.Data.Append(Components);
}

void EmitLogicalOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse)
{
	EnablePreshader2(PreshaderData);

	// Make sure this is a logical opcode, and isn't a variant.  The first opcode in each group of 3 is the default version of the opcode.
	check(Op >= EPreshader2Opcode::LogicalFirst && Op <= EPreshader2Opcode::LogicalLast);
	check(((int32)Op - (int32)EPreshader2Opcode::LogicalFirst) % 3 == 0);
	check(Dimension >= 1 && Dimension <= 4);

	const bool bUnary = Op == EPreshader2Opcode::Not;

	if (bReuse)
	{
		// Reuse previous result doesn't support scalar for the first argument, since the first argument's dimension is taken from the previous op.
		check(bAScalar == false);

		PreshaderData.Data.Add((uint8)Op + 2);										// Reuse previous result variant
		if (!bUnary)
		{
			AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
		}
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op);										// Default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 1);									// In place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);
		if (!bUnary)
		{
			AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
		}
		PreshaderData.Data.Add(Dimension | (bAScalar ? 0 : 1u << 5));
	}
}

void EmitCompareOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Opcode Op, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 AOffset, uint16 BOffset, bool bAScalar, bool bBScalar, bool bReuse)
{
	EnablePreshader2(PreshaderData);

	// Make sure this is a comparison opcode, and isn't a variant.  The first opcode in each group of 3 is the default version of the opcode.
	check(Op >= EPreshader2Opcode::CompareFirst && Op <= EPreshader2Opcode::CompareLast);
	check(((int32)Op - (int32)EPreshader2Opcode::CompareFirst) % 3 == 0);
	check(Dimension >= 1 && Dimension <= 4);
	check(Type != EPreshader2Type::LWC);
	check(Type != EPreshader2Type::Double || PreshaderData.bPreFixup || (((AOffset | BOffset) & 1) == 0));

	if (bReuse)
	{
		// The previous result is the first argument, with Type and Dimension also taken from the previous op.
		check(bAScalar == false);

		PreshaderData.Data.Add((uint8)Op + 2);										// Reuse previous result variant
		AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)Op);										// Default variant
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)Op + 1);									// In place variant
		}
		AppendOffset(PreshaderData.Data, AOffset);
		AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : 1u << 5));
	}
}

void EmitSelectOp(UE::Shader::FPreshaderData& PreshaderData, EPreshader2Type Type, uint8 Dimension, uint16 ResultOffset, uint16 ConditionOffset, uint16 AOffset, uint16 BOffset, bool bConditionScalar, bool bAScalar, bool bBScalar, bool bReuse)
{
	EnablePreshader2(PreshaderData);

	check(Dimension >= 1 && Dimension <= 4);
	check(Type != EPreshader2Type::LWC);
	check(Type != EPreshader2Type::Double || PreshaderData.bPreFixup || (((ResultOffset | AOffset | BOffset) & 1) == 0));

	if (bReuse)
	{
		// The previous result is the first value argument, with Type and Dimension also taken from the previous op.
		check(bAScalar == false);

		PreshaderData.Data.Add((uint8)EPreshader2Opcode::Select_Reuse);
		AppendOffsetAndInc(PreshaderData.Data, ConditionOffset, bConditionScalar);
		AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
	}
	else
	{
		if (ResultOffset != AOffset || PreshaderData.bPreFixup)
		{
			PreshaderData.Data.Add((uint8)EPreshader2Opcode::Select);
			AppendOffset(PreshaderData.Data, ResultOffset);
		}
		else
		{
			PreshaderData.Data.Add((uint8)EPreshader2Opcode::Select_InPlace);
		}
		AppendOffset(PreshaderData.Data, AOffset);
		AppendOffsetAndInc(PreshaderData.Data, ConditionOffset, bConditionScalar);
		AppendOffsetAndInc(PreshaderData.Data, BOffset, bBScalar);
		PreshaderData.Data.Add(Dimension | ((uint8)Type << 6) | (bAScalar ? 0 : 1u << 5));
	}
}

void EmitUnpackBoolOp(UE::Shader::FPreshaderData& PreshaderData, uint8 Dimension, uint16 ResultOffset, uint16 PackedBitOffset)
{
	EnablePreshader2(PreshaderData);

	// Pre-fixup, PackedBitOffset is a register index rather than a bit offset.
	check(Dimension >= 1 && Dimension <= 4);
	check(PreshaderData.bPreFixup || (PackedBitOffset & 31) + Dimension <= 32);

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::UnpackBool);
	AppendOffset(PreshaderData.Data, ResultOffset);
	AppendOffset(PreshaderData.Data, PackedBitOffset);
	PreshaderData.Data.Add(Dimension);
}

void EmitPackBoolOp(UE::Shader::FPreshaderData& PreshaderData, uint8 Dimension, uint16 PackedBitOffset, uint16 SourceOffset)
{
	EnablePreshader2(PreshaderData);

	check(Dimension >= 1 && Dimension <= 4);
	check(PreshaderData.bPreFixup || (PackedBitOffset & 31) + Dimension <= 32);

	PreshaderData.Data.Add((uint8)EPreshader2Opcode::PackBool);
	AppendOffset(PreshaderData.Data, PackedBitOffset);
	AppendOffset(PreshaderData.Data, SourceOffset);
	PreshaderData.Data.Add(Dimension);
}

static void OpFixup(const FOpConstant&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), ResultOffset(2), Dimension+Type(1), Data(N)
	ResultOffset = Remap[FetchOffset(OpcodePtr)];
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	const uint8* DataPtr = OpcodePtr + 3;
	int32 ElementSize = Type == EPreshader2Type::Double ? 8 : 4;
	int32 CopySize = Dimension * ElementSize;

	EmitConstantOp(PreshaderOut, Type, Dimension, ResultOffset, DataPtr);

	OpcodePtr = DataPtr + CopySize;
}

static void OpFixup(const FOpMove&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	check(!"Attempting to fixup wrong version of Move op!  Use EmitMoveOpForFixup when using FixupAndCompress.");
	UE_ASSUME(false);
}

static void OpFixup(const FOpMoveForFixup&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	Dimension = OpcodePtr[0];
	ResultOffset = Remap[FetchOffset(OpcodePtr + 1)];
	uint8 ComponentStart = OpcodePtr[3];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;
	OpcodePtr += 4;

	int32 ElementSizeInWords = Type == EPreshader2Type::Double ? 2 : 1;
	ResultOffset += ElementSizeInWords * ComponentStart;

	TArray<uint16, TFixedAllocator<4>> SourceOffsets;
	SourceOffsets.SetNumUninitialized(Dimension);
	for (int32 RegisterIndex = 0; RegisterIndex < Dimension; RegisterIndex++, OpcodePtr += 2)
	{
		SourceOffsets[RegisterIndex] = Remap[FetchOffset(OpcodePtr)];
	}
	for (int32 RegisterIndex = 0; RegisterIndex < Dimension; RegisterIndex++, OpcodePtr++)
	{
		SourceOffsets[RegisterIndex] += ElementSizeInWords * OpcodePtr[0];
	}

	EmitMoveOp(PreshaderOut, Type, ResultOffset, SourceOffsets);
}

static void OpFixup(const FOpUnpackBool&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	ResultOffset = Remap[FetchOffset(OpcodePtr)];
	uint16 PackedBitOffset = Remap[FetchOffset(OpcodePtr + 2)];
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	OpcodePtr += 5;

	EmitUnpackBoolOp(PreshaderOut, (uint8)Dimension, (uint16)ResultOffset, PackedBitOffset);
}

static void OpFixup(const FOpPackBool&, UE::Shader::FPreshaderData& PreshaderOut, TConstArrayView<uint16> Remap, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	uint16 PackedBitOffset = Remap[FetchOffset(OpcodePtr)];
	uint16 SourceOffset = Remap[FetchOffset(OpcodePtr + 2)];
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	ResultOffset = INDEX_NONE;
	OpcodePtr += 5;

	EmitPackBoolOp(PreshaderOut, (uint8)Dimension, PackedBitOffset, SourceOffset);
}


// --------------------------------------------------------------------------------------------------------------------------------------------------------
//
//	FixupAndCompress implementation.
//
// --------------------------------------------------------------------------------------------------------------------------------------------------------

// FixupAndCompress emits new opcodes with remapped offsets, and attempts to emit compressed opcodes where possible.
#define PRESHADER2_UNARY_OP(OP_NAME, ALLOW_INTEGER) \
	case EPreshader2Opcode::OP_NAME:																														\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																										\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																										\
		Dimension = OpcodePtr[4];								/* Dimension value which may include extra payload */										\
		Type = EPreshader2Type(Dimension >> 6);																												\
		DestType = EPreshader2Type((Dimension >> 4) & 0x3);		/* DestType is included in payload for Cast operation */									\
		Dimension = Dimension & 7;								/* Dimension with payload removed */														\
		OpcodePtr += 5;																																		\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension);			\
		EmitUnaryOp(PreshaderOut, Opcode, Type, Dimension, ResultOffset, AOffset, bReuse, DestType);														\
		break;

// FixupAndCompress should be passed input with unique registers, where reuse cannot occur, so we can leave these macros empty.
#define PRESHADER2_UNARY_OP_CAST_REUSE(OP_NAME)
#define PRESHADER2_UNARY_OP_CAST_REUSE_LAST(OP_NAME)

// Can reuse PRESHADER2_UNARY_OP
#define PRESHADER2_UNARY_OP_CUSTOM(OP_NAME) PRESHADER2_UNARY_OP(OP_NAME, false)

#define PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		BOffset = FetchOffset(OpcodePtr + 4);			/* Need to do Remap below after removing BInc from value */			\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset = Remap[BOffset & 0x7fff];																					\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;	\
		EmitBinaryOp(PreshaderOut, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc==0, BInc==0, bReuse);		\
		break;																												\
	case EPreshader2Opcode::OP_NAME ## _Const:																				\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		Dimension = OpcodePtr[4];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		Swapped = (Dimension >> 3) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;					\
		OpcodePtr += EmitBinaryConstOp(PreshaderOut, EPreshader2Opcode::OP_NAME, Type, Dimension, ResultOffset, AOffset, OpcodePtr, AInc==0, BInc==0, bReuse, !!Swapped);	\
		break;

#define PRESHADER2_BINARY_OP_NONCOMM(OP_NAME, ALLOW_INTEGER) PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER)

#define PRESHADER2_BINARY_OP_CUSTOM(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		BOffset = Remap[FetchOffset(OpcodePtr + 4)];																		\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
		EmitBinaryOp(PreshaderOut, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc==0, BInc==0);				\
		break;

#define PRESHADER2_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		OpFixup(FOp ## OP_NAME(), PreshaderOut, Remap, OpcodePtr, Type, Dimension, ResultOffset);							\
		break;

#define PRESHADER2_LOGICAL_UNARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		Dimension = OpcodePtr[4];																							\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		Type = EPreshader2Type::Integer;																					\
		OpcodePtr += 5;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;		\
		EmitLogicalOp(PreshaderOut, Opcode, Dimension, ResultOffset, AOffset, 0, AInc==0, false, bReuse);					\
		break;

#define PRESHADER2_LOGICAL_BINARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		BOffset = FetchOffset(OpcodePtr + 4);			/* Need to do Remap below after removing BInc from value */			\
		Dimension = OpcodePtr[6];																							\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset = Remap[BOffset & 0x7fff];																					\
		Dimension = Dimension & 7;																							\
		Type = EPreshader2Type::Integer;																					\
		OpcodePtr += 7;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;		\
		EmitLogicalOp(PreshaderOut, Opcode, Dimension, ResultOffset, AOffset, BOffset, AInc==0, BInc==0, bReuse);			\
		break;

// Reuse depends on the previous result matching the input type, while the type remembered for the next op is the integer result type.
#define PRESHADER2_COMPARE_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		BOffset = FetchOffset(OpcodePtr + 4);			/* Need to do Remap below after removing BInc from value */			\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset = Remap[BOffset & 0x7fff];																					\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;		\
		EmitCompareOp(PreshaderOut, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc==0, BInc==0, bReuse);		\
		Type = EPreshader2Type::Integer;																					\
		break;

#define PRESHADER2_SELECT_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = Remap[FetchOffset(OpcodePtr)];																		\
		AOffset = Remap[FetchOffset(OpcodePtr + 2)];																		\
		ConditionOffset = FetchOffset(OpcodePtr + 4);	/* Need to do Remap below after removing increments from values */	\
		BOffset = FetchOffset(OpcodePtr + 6);																				\
		Dimension = OpcodePtr[8];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		ConditionInc = (ConditionOffset >> 15) & 1;																			\
		ConditionOffset = Remap[ConditionOffset & 0x7fff];																	\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset = Remap[BOffset & 0x7fff];																					\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 9;																										\
		bReuse = (ResultOffset == AOffset) && (PreviousResultOffset == ResultOffset) && (PreviousType == Type) && (PreviousDimension == Dimension) && AInc;		\
		EmitSelectOp(PreshaderOut, Type, Dimension, ResultOffset, ConditionOffset, AOffset, BOffset, ConditionInc==0, AInc==0, BInc==0, bReuse);	\
		break;


void FixupAndCompress(UE::Shader::FPreshaderData& PreshaderOut, const UE::Shader::FPreshaderData& PreshaderIn, TConstArrayView<uint16> Remap)
{
	check(&PreshaderOut != &PreshaderIn && PreshaderOut.Data.IsEmpty());

	// If empty (no opcodes generated), bPreshader2 won't have been set.
	check(PreshaderIn.bPreshader2 || PreshaderIn.Data.IsEmpty());

	const uint8* OpcodePtr = PreshaderIn.Data.GetData();
	const uint8* OpcodeEnd = OpcodePtr + PreshaderIn.Data.Num();

	// Variables that are preserved between loop iterations, for "Reuse" opcode variants
	EPreshader2Type PreviousType = EPreshader2Type::Float;
	int32 PreviousDimension = 0;
	int32 PreviousResultOffset = 0;

	while (OpcodePtr < OpcodeEnd)
	{
		const EPreshader2Opcode Opcode = (EPreshader2Opcode)*OpcodePtr;
		OpcodePtr++;

		// Temporaries, to reduce clutter in the case statement macros
		EPreshader2Type Type = EPreshader2Type::Float;
		int32 Dimension = 0;
		int32 ResultOffset = 0;
		int32 AOffset;
		int32 BOffset;
		int32 AInc;
		int32 BInc;
		int32 Swapped;
		int32 ConditionOffset;
		int32 ConditionInc;
		bool bReuse;
		EPreshader2Type DestType;

		switch (Opcode)
		{
			#include "Shader/Preshader2Opcodes.inl"

		default:
			check(!"Invalid in-place or reuse opcode variant passed to UE::Preshader2::FixupAndCompress!");
			UE_ASSUME(false);
		}

		PreviousType = Type;
		PreviousDimension = Dimension;
		PreviousResultOffset = ResultOffset;
	}

	// Copy other fields.
	PreshaderOut.bPreshader2 = PreshaderIn.bPreshader2;
	PreshaderOut.Preshader2TemporarySize = PreshaderIn.Preshader2TemporarySize;
	PreshaderOut.Names = PreshaderIn.Names;
}

#undef PRESHADER2_UNARY_OP
#undef PRESHADER2_BINARY_OP
#undef PRESHADER2_BINARY_OP_NONCOMM
#undef PRESHADER2_UNARY_OP_CAST_REUSE
#undef PRESHADER2_UNARY_OP_CAST_REUSE_LAST
#undef PRESHADER2_UNARY_OP_CUSTOM
#undef PRESHADER2_BINARY_OP_CUSTOM
#undef PRESHADER2_OP
#undef PRESHADER2_LOGICAL_UNARY_OP
#undef PRESHADER2_LOGICAL_BINARY_OP
#undef PRESHADER2_COMPARE_OP
#undef PRESHADER2_SELECT_OP

} // namespace UE::Preshader2

#endif // WITH_EDITOR
