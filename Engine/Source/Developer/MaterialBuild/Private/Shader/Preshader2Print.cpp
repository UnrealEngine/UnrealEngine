// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shader/Preshader2Build.h"
#include "Shader/Preshader2Private.h"

#if WITH_EDITORONLY_DATA

namespace UE::Preshader2
{

#define PRESHADER2_UNARY_OP(OP_NAME, ALLOW_INTEGER)	\
	TEXT(#OP_NAME),									\
	TEXT(#OP_NAME "_InPlace"),						\
	TEXT(#OP_NAME "_Reuse"),

#define PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER)	\
	TEXT(#OP_NAME),										\
	TEXT(#OP_NAME "_InPlace"),							\
	TEXT(#OP_NAME "_Reuse"),							\
	TEXT(#OP_NAME "_Const"),							\
	TEXT(#OP_NAME "_ConstInPlace"),						\
	TEXT(#OP_NAME "_ConstReuse"),						\
	TEXT(#OP_NAME "_ConstReuseScalar"),

#define PRESHADER2_BINARY_OP_NONCOMM(OP_NAME, ALLOW_INTEGER)	\
	TEXT(#OP_NAME),												\
	TEXT(#OP_NAME "_InPlace"),									\
	TEXT(#OP_NAME "_Reuse"),									\
	TEXT(#OP_NAME "_Const"),									\
	TEXT(#OP_NAME "_ConstInPlace"),								\
	TEXT(#OP_NAME "_ConstReuse"),								\
	TEXT(#OP_NAME "_ConstReuseScalar"),							\
	TEXT(#OP_NAME "_ConstSwapReuse"),							\
	TEXT(#OP_NAME "_ConstSwapReuseScalar"),

#define PRESHADER2_UNARY_OP_CAST_REUSE(OP_NAME) TEXT(#OP_NAME),
#define PRESHADER2_UNARY_OP_CAST_REUSE_LAST(OP_NAME) TEXT(#OP_NAME),
#define PRESHADER2_UNARY_OP_CUSTOM(OP_NAME) TEXT(#OP_NAME),
#define PRESHADER2_BINARY_OP_CUSTOM(OP_NAME) TEXT(#OP_NAME),
#define PRESHADER2_OP(OP_NAME) TEXT(#OP_NAME),

#define PRESHADER2_PREDICATE_OP(OP_NAME)	\
	TEXT(#OP_NAME),							\
	TEXT(#OP_NAME "_InPlace"),				\
	TEXT(#OP_NAME "_Reuse"),

#define PRESHADER2_LOGICAL_UNARY_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_LOGICAL_BINARY_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_COMPARE_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)
#define PRESHADER2_SELECT_OP(OP_NAME) PRESHADER2_PREDICATE_OP(OP_NAME)

static const TCHAR* GPreshader2OpcodeNames[] =
{
	TEXT("Invalid"),
	#include "Shader/Preshader2Opcodes.inl"
};

#undef PRESHADER2_UNARY_OP
#undef PRESHADER2_BINARY_OP
#undef PRESHADER2_BINARY_OP_NONCOMM
#undef PRESHADER2_UNARY_OP_CAST_REUSE
#undef PRESHADER2_UNARY_OP_CAST_REUSE_LAST
#undef PRESHADER2_UNARY_OP_CUSTOM
#undef PRESHADER2_BINARY_OP_CUSTOM
#undef PRESHADER2_OP
#undef PRESHADER2_PREDICATE_OP
#undef PRESHADER2_LOGICAL_UNARY_OP
#undef PRESHADER2_LOGICAL_BINARY_OP
#undef PRESHADER2_COMPARE_OP
#undef PRESHADER2_SELECT_OP

static const TCHAR* GPreshader2TypeNames[] =
{
	TEXT("float"),		// EPreshader2Type::Float
	TEXT("double"),		// EPreshader2Type::Double
	TEXT("int"),		// EPreshader2Type::Integer,
	TEXT("LWC"),		// EPreshader2Type::LWC
};

static const TCHAR* GPreshader2DimensionNames[] =
{
	TEXT("?"),			// Invalid zero dimension
	TEXT(""),			// Use an empty string for one
	TEXT("2"),
	TEXT("3"),
	TEXT("4"),
	TEXT("5"),			// Fill out the array to avoid static analysis warnings when reading from it,
	TEXT("6"),			// even though valid opcodes won't have dimensions above 4 set.
	TEXT("7"),
};

// Table of swizzles by first component index and component count
static const TCHAR* GPreshader2LinearSwizzles[4][5] =
{
	{ TEXT(".?"), TEXT(".x"), TEXT(".xy"), TEXT(".xyz"), TEXT(".xyzw") },
	{ TEXT(".?"), TEXT(".y"), TEXT(".yz"), TEXT(".yzw"), TEXT(".????") },
	{ TEXT(".?"), TEXT(".z"), TEXT(".zw"), TEXT(".???"), TEXT(".????") },
	{ TEXT(".?"), TEXT(".w"), TEXT(".??"), TEXT(".???"), TEXT(".????") },
};

const TCHAR* GetOpcodeName(EPreshader2Opcode Opcode)
{
	return GPreshader2OpcodeNames[(uint8)Opcode];
}

struct FPrintContext
{
	FPrintContext(TConstArrayView<FPrintParameterInfo> InParameterInfos, TConstArrayView<FScriptName> InNames, bool bInPreFixup, TArray<FString>& OutInstructions)
		: ParameterInfos(InParameterInfos), Names(InNames), bPreFixup(bInPreFixup), Instructions(OutInstructions)
	{
		// Packed bool parameters use bit offsets, which are looked up separately in GetPackedParameterAtBit.
		uint16 MaxParameterOffset = 0;
		for (const FPrintParameterInfo& ParameterInfo : ParameterInfos)
		{
			if (!ParameterInfo.bPackedBool)
			{
				MaxParameterOffset = FMath::Max(MaxParameterOffset, (uint16)(ParameterInfo.Offset + ParameterInfo.ComponentCount * (ParameterInfo.bDouble ? 2 : 1)));
			}
		}

		ParameterLookup.SetNumUninitialized(MaxParameterOffset);
		FMemory::Memset(ParameterLookup.GetData(), 0xff, ParameterLookup.Num() * sizeof(uint16));

		for (int32 ParameterIndex = 0; ParameterIndex < ParameterInfos.Num(); ParameterIndex++)
		{
			const FPrintParameterInfo& ParameterInfo = ParameterInfos[ParameterIndex];
			if (ParameterInfo.bPackedBool)
			{
				continue;
			}

			int32 WordCount = ParameterInfo.ComponentCount * (ParameterInfo.bDouble ? 2 : 1);

			for (int32 WordIndex = 0; WordIndex < WordCount; WordIndex++)
			{
				ParameterLookup[ParameterInfo.Offset + WordIndex] = (uint16)ParameterIndex;
			}
		}
	}

	void MarkOffsetWritten(int32 Offset, int32 Dimension, bool bDouble)
	{
		if (bDouble)
		{
			Dimension *= 2;
		}
		for (int32 Index = 0; Index < Dimension; Index++)
		{
			if (Offset + Index < ParameterLookup.Num())
			{
				ParameterLookup[Offset + Index] = UINT16_MAX;
			}
		}
	}

	// OutComponentStart specifies the start component being fetched from the parameter
	const FScriptName GetParameterAtOffset(int32 Offset, int32& OutComponentStart)
	{
		if (Offset < ParameterLookup.Num() && ParameterLookup[Offset] != UINT16_MAX)
		{
			FPrintParameterInfo ParameterInfo = ParameterInfos[ParameterLookup[Offset]];
			OutComponentStart = ParameterInfo.bDouble ? (Offset - ParameterInfo.Offset) / 2 : Offset - ParameterInfo.Offset;
			return ParameterInfo.Name;
		}

		OutComponentStart = 0;
		return FScriptName();
	}

	FScriptName GetPackedParameterAtBit(int32 PackedBitOffset) const
	{
		for (const FPrintParameterInfo& ParameterInfo : ParameterInfos)
		{
			if (ParameterInfo.bPackedBool && PackedBitOffset >= ParameterInfo.Offset && PackedBitOffset < ParameterInfo.Offset + ParameterInfo.ComponentCount)
			{
				return ParameterInfo.Name;
			}
		}
		return FScriptName();
	}

	// Prints a packed bool location as its buffer word plus bit range, for example [5].y bits 3-4.
	void AppendPackedLocation(int32 PackedBitOffset, int32 Dimension, FString& InoutResult)
	{
		if (bPreFixup)
		{
			// Pre-fixup, the packed location is a register index.
			InoutResult.Appendf(TEXT("_%d"), PackedBitOffset);
			return;
		}

		int32 WordOffset = PackedBitOffset >> 5;
		int32 BitOffset = PackedBitOffset & 31;
		InoutResult.Appendf(TEXT("[%d]%s "), WordOffset / 4, GPreshader2LinearSwizzles[WordOffset % 4][1]);
		if (Dimension > 1)
		{
			InoutResult.Appendf(TEXT("bits %d-%d"), BitOffset, BitOffset + Dimension - 1);
		}
		else
		{
			InoutResult.Appendf(TEXT("bit %d"), BitOffset);
		}

		FScriptName ParameterName = GetPackedParameterAtBit(PackedBitOffset);
		if (!ParameterName.IsNone())
		{
			InoutResult.Append(TEXT(" \""));
			InoutResult.Append(*ParameterName.ToString());
			InoutResult.AppendChar(TEXT('\"'));
		}
	}

	void AppendUniformLocation(EPreshader2Type Type, int32 Dimension, int32 Offset, int32 ComponentStart, FString& InoutResult, FScriptName ParameterName = {})
	{
		if (bPreFixup)
		{
			// Pre-fixup, offsets are register indices, not offsets in the uniform buffer, so just print them as integers prefixed by underscore.
			InoutResult.Appendf(TEXT("_%d%s"), Offset, GPreshader2LinearSwizzles[ComponentStart][Dimension]);
		}
		else
		{
			// Note that the Preshader system supports locations that span float4 buffer elements, such as LWC which uses two float4 vectors.
			// Also, there's technically no alignment requirement for temporaries not accessed in the final buffer (the Preshader system sees
			// a flat array of words), and those need to print in some way (although for readability when debugging and simplicty of temporary
			// register allocation, we may choose not to use element spanning intermediates in practice).  We'll wrap to the next buffer
			// element and keep printing words that are being accessed in the current operation, for example [0].xyzw[1].xyzw or [0].w[1].xy.
			// It's not proper HLSL syntax, but it hopefully communicates the idea reasonably.
			int32 WordCount = Type == EPreshader2Type::Double || Type == EPreshader2Type::LWC ? Dimension * 2 : Dimension;
			bool bNeedComma = false;
			while (WordCount > 0)
			{
				if (bNeedComma)
				{
					InoutResult.Append(TEXT(", "));
				}
				bNeedComma = true;

				// Figure out how many words we need to print at the current offset
				int32 WordsToPrint = FMath::Min(4 - Offset % 4, WordCount);
				InoutResult.Appendf(TEXT("[%d]%s"), Offset / 4, GPreshader2LinearSwizzles[Offset % 4][WordsToPrint]);

				WordCount -= WordsToPrint;
				Offset += WordsToPrint;
			}
		}

		if (!ParameterName.IsNone())
		{
			InoutResult.Append(TEXT(" \""));
			InoutResult.Append(*ParameterName.ToString());
			InoutResult.AppendChar(TEXT('\"'));
		}
	}

	TConstArrayView<FPrintParameterInfo> ParameterInfos;

	// For each buffer location, holds what parameter was written there for quick lookup.  If something else overwrites
	// that offset, the values are cleared to UINT16_MAX.
	TArray<uint16> ParameterLookup;

	TConstArrayView<FScriptName> Names;

	bool bPreFixup;

	// Output list of instructions written to.
	TArray<FString>& Instructions;
};

static void UnaryPrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type& Type, int32 Dimension, int32 ResultOffset, int32 AOffset)
{
	// By design, the macros that implement unary ops pass the Dimension byte unmodified, to allow clients to store data in it.
	// Mask the low bits to get the actual dimension.
	Dimension &= 0x7;

	int32 ComponentStart;
	FScriptName ParameterName = Context.GetParameterAtOffset(AOffset, ComponentStart);
	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];

	FString Result;
	Context.AppendUniformLocation(Type, Opcode == EPreshader2Opcode::Length ? 1 : Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s("), GPreshader2OpcodeNames[(int32)Opcode]);
	Context.AppendUniformLocation(Type, Dimension, AOffset, 0, Result, ParameterName);
	Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void BinaryPrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	int32 AComponent;
	int32 BComponent;
	FScriptName AParameter = Context.GetParameterAtOffset(AOffset, AComponent);
	FScriptName BParameter = Context.GetParameterAtOffset(BOffset, BComponent);
	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];

	FString Result;
	Context.AppendUniformLocation(Type, Opcode == EPreshader2Opcode::Dot ? 1 : Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s("), GPreshader2OpcodeNames[(int32)Opcode]);
	Context.AppendUniformLocation(Type, AInc ? Dimension : 1, AOffset, 0, Result, AParameter);
	Result.Append(TEXT(", "));
	Context.AppendUniformLocation(Type, BInc ? Dimension : 1, BOffset, 0, Result, BParameter);
	Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void BinaryPrintConst(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, const uint8*& BData, int32 AInc, int32 BInc, int32 Swapped)
{
	// Copy data to an aligned buffer
	double BDataCopy[4];
	int32 CopyNum = BInc ? Dimension : 1;
	int32 CopySize = CopyNum * (Type == EPreshader2Type::Double ? 8 : 4);
	FMemory::Memcpy(BDataCopy, BData, CopySize);

	// Increment input pointer by copy size
	BData += CopySize;

	int32 AComponent;
	FScriptName AParameter = Context.GetParameterAtOffset(AOffset, AComponent);
	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];
	const TCHAR* ADimension = GPreshader2DimensionNames[AInc ? Dimension : 1];

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s("), GPreshader2OpcodeNames[(int32)Opcode]);

	if (!Swapped)
	{
		// If swapped, we print "A" second below (and the constant goes first)
		Context.AppendUniformLocation(Type, AInc ? Dimension : 1, AOffset, 0, Result, AParameter);
		Result.Append(TEXT(", { "));
	}
	else
	{
		Result.Append(TEXT("{ "));
	}

	int32 BNum = BInc ? Dimension : 1;
	for (int32 Index = 0; Index < BNum; Index++)
	{
		if (Index)
		{
			Result.Append(TEXT(", "));
		}
		switch (Type)
		{
		case EPreshader2Type::Float:    Result.Appendf(TEXT("%ff"), AsFloat(BDataCopy, 0, Index));  break;
		case EPreshader2Type::Integer:  Result.Appendf(TEXT("%d"), AsInt(BDataCopy, 0, Index));  break;
		case EPreshader2Type::Double:
		case EPreshader2Type::LWC:		Result.Appendf(TEXT("%lf"), AsDouble(BDataCopy, 0, Index));  break;
		}
	}

	if (Swapped)
	{
		Result.Append(TEXT(" }, "));
		Context.AppendUniformLocation(Type, AInc ? Dimension : 1, AOffset, 0, Result, AParameter);
		Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);
	}
	else
	{
		Result.Appendf(TEXT(" })  %s%s"), TypeName, DimensionName);
	}

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

// Prints an op whose inputs are listed in Offsets / Incs, with InputTypes giving the type of each input.  Predicates print as Integer locations.
static void PredicatePrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type ResultType, int32 Dimension, int32 ResultOffset, TConstArrayView<int32> Offsets, TConstArrayView<int32> Incs, TConstArrayView<EPreshader2Type> InputTypes, const TCHAR* TypeSuffix)
{
	// Fetch parameter names before the result location is marked as written, as the result may overwrite an input.
	TArray<FScriptName, TFixedAllocator<3>> Parameters;
	for (int32 InputIndex = 0; InputIndex < Offsets.Num(); InputIndex++)
	{
		int32 ComponentStart;
		Parameters.Add(Context.GetParameterAtOffset(Offsets[InputIndex], ComponentStart));
	}

	FString Result;
	Context.AppendUniformLocation(ResultType, Dimension, ResultOffset, 0, Result);
	Result.Appendf(TEXT(" = %s("), GPreshader2OpcodeNames[(int32)Opcode]);
	for (int32 InputIndex = 0; InputIndex < Offsets.Num(); InputIndex++)
	{
		if (InputIndex)
		{
			Result.Append(TEXT(", "));
		}
		Context.AppendUniformLocation(InputTypes[InputIndex], Incs[InputIndex] ? Dimension : 1, Offsets[InputIndex], 0, Result, Parameters[InputIndex]);
	}
	Result.Appendf(TEXT(")  %s"), TypeSuffix);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, ResultType == EPreshader2Type::Double);
}

static void LogicalPrint(FPrintContext& Context, EPreshader2Opcode Opcode, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc, bool bUnary)
{
	const EPreshader2Type InputTypes[] = { EPreshader2Type::Integer, EPreshader2Type::Integer };
	const int32 Offsets[] = { AOffset, BOffset };
	const int32 Incs[] = { AInc, BInc };
	const int32 NumInputs = bUnary ? 1 : 2;

	FString TypeSuffix = FString::Printf(TEXT("bool%s"), GPreshader2DimensionNames[Dimension]);
	PredicatePrint(Context, Opcode, EPreshader2Type::Integer, Dimension, ResultOffset, MakeArrayView(Offsets, NumInputs), MakeArrayView(Incs, NumInputs), MakeArrayView(InputTypes, NumInputs), *TypeSuffix);
}

static void ComparePrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 AOffset, int32 BOffset, int32 AInc, int32 BInc)
{
	const EPreshader2Type InputTypes[] = { Type, Type };
	const int32 Offsets[] = { AOffset, BOffset };
	const int32 Incs[] = { AInc, BInc };

	FString TypeSuffix = FString::Printf(TEXT("%s%s -> bool%s"), GPreshader2TypeNames[(int32)Type], GPreshader2DimensionNames[Dimension], GPreshader2DimensionNames[Dimension]);
	PredicatePrint(Context, Opcode, EPreshader2Type::Integer, Dimension, ResultOffset, MakeArrayView(Offsets), MakeArrayView(Incs), MakeArrayView(InputTypes), *TypeSuffix);
}

static void SelectPrint(FPrintContext& Context, EPreshader2Opcode Opcode, EPreshader2Type Type, int32 Dimension, int32 ResultOffset, int32 ConditionOffset, int32 AOffset, int32 BOffset, int32 ConditionInc, int32 AInc, int32 BInc)
{
	const EPreshader2Type InputTypes[] = { EPreshader2Type::Integer, Type, Type };
	const int32 Offsets[] = { ConditionOffset, AOffset, BOffset };
	const int32 Incs[] = { ConditionInc, AInc, BInc };

	FString TypeSuffix = FString::Printf(TEXT("%s%s"), GPreshader2TypeNames[(int32)Type], GPreshader2DimensionNames[Dimension]);
	PredicatePrint(Context, Opcode, Type, Dimension, ResultOffset, MakeArrayView(Offsets), MakeArrayView(Incs), MakeArrayView(InputTypes), *TypeSuffix);
}

void OpPrint(const FOpUnpackBool&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), ResultOffset(2), PackedBitOffset(2), Dimension(1)
	ResultOffset = FetchOffset(OpcodePtr);
	int32 PackedBitOffset = FetchOffset(OpcodePtr + 2);
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	OpcodePtr += 5;

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Append(TEXT(" = UnpackBool("));
	Context.AppendPackedLocation(PackedBitOffset, Dimension, Result);
	Result.Appendf(TEXT(")  bool%s"), GPreshader2DimensionNames[Dimension]);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, false);
}

void OpPrint(const FOpPackBool&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), PackedBitOffset(2), SourceOffset(2), Dimension(1)
	int32 PackedBitOffset = FetchOffset(OpcodePtr);
	int32 SourceOffset = FetchOffset(OpcodePtr + 2);
	Dimension = OpcodePtr[4] & 0x7;
	Type = EPreshader2Type::Integer;
	ResultOffset = INDEX_NONE;
	OpcodePtr += 5;

	FString Result;
	Context.AppendPackedLocation(PackedBitOffset, Dimension, Result);
	Result.Append(TEXT(" = PackBool("));
	Context.AppendUniformLocation(Type, Dimension, SourceOffset, 0, Result);
	Result.Appendf(TEXT(")  bool%s"), GPreshader2DimensionNames[Dimension]);

	Context.Instructions.Add(Result);
}

void OpPrint(const FOpMove&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	uint8 CountData = OpcodePtr[0];
	ResultOffset = FetchOffset(OpcodePtr + 1);
	OpcodePtr += 3;

	// MoveNum and MoveSizes here are all one less than their actual count
	uint8 MoveNum = (CountData & 0x3);
	uint8 MoveSizes[4] =
	{
		((CountData >> 2) & 0x3),			// 2 bit first move size
		((CountData >> 4) & 0x3),			// 2 bit second move size
		((ResultOffset >> 15) & 0x1),		// 1 bit third move size
		0									// 0 bit implicit fourth move size
	};
	Type = (EPreshader2Type)(CountData >> 6);
	ResultOffset &= 0x7fff;

	// Compute dimension first, rather than in loop below, so we can print it.
	Dimension = 0;
	for (int32 MoveIndex = 0; MoveIndex <= MoveNum; ++MoveIndex)
	{
		Dimension += MoveSizes[MoveIndex] + 1;
	}

	int32 ElementSizeInWords = Type == EPreshader2Type::Double ? 2 : 1;

	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[MoveNum + 1];

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Append(TEXT(" = Move("));

	bool bFirstElement = true;
	for (int32 MoveIndex = 0; MoveIndex <= MoveNum; ++MoveIndex, OpcodePtr += 2)
	{
		int32 SourceOffset = FetchOffset(OpcodePtr);

		for (int32 MoveWord = 0; MoveWord <= MoveSizes[MoveIndex]; ++MoveWord)
		{
			if (!bFirstElement)
			{
				Result.Append(TEXT(", "));
			}
			bFirstElement = false;

			Context.AppendUniformLocation(Type, ElementSizeInWords, SourceOffset + MoveWord * ElementSizeInWords, 0, Result);
		}
	}
	Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void OpPrint(const FOpMoveForFixup&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	Dimension = OpcodePtr[0];
	ResultOffset = FetchOffset(OpcodePtr + 1);
	uint8 ComponentStart = OpcodePtr[3];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;
	OpcodePtr += 4;

	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];

	TArray<uint16, TFixedAllocator<4>> SourceOffsets;
	SourceOffsets.SetNumUninitialized(Dimension);
	for (int32 RegisterIndex = 0; RegisterIndex < Dimension; RegisterIndex++, OpcodePtr += 2)
	{
		SourceOffsets[RegisterIndex] = FetchOffset(OpcodePtr);
	}
	TConstArrayView<uint8> SourceRegisters(OpcodePtr, Dimension);
	OpcodePtr += Dimension;

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, ComponentStart, Result);
	Result.Append(TEXT(" = MoveForFixup("));

	for (int32 Index = 0; Index < Dimension; ++Index)
	{
		if (Index)
		{
			Result.Append(TEXT(", "));
		}
		Result.Appendf(TEXT("_%d%s"), (int32)SourceOffsets[Index], GPreshader2LinearSwizzles[SourceRegisters[Index]][1]);
	}
	Result.Appendf(TEXT(")  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

void OpPrint(const FOpConstant&, FPrintContext& Context, EPreshader2Opcode Opcode, const uint8*& OpcodePtr, EPreshader2Type& Type, int32& Dimension, int32& ResultOffset)
{
	// Opcode(1), ResultOffset(2), Dimension+Type(1), Data(N)
	ResultOffset = FetchOffset(OpcodePtr);
	Dimension = OpcodePtr[2];
	Type = (EPreshader2Type)(Dimension >> 6);
	Dimension = Dimension & 0x7;

	// Copy data to an aligned buffer
	double DataCopy[4];
	const uint8* DataPtr = OpcodePtr + 3;
	int32 ElementSize = Type == EPreshader2Type::Double ? 8 : 4;
	int32 CopySize = Dimension * ElementSize;
	FMemory::Memcpy(DataCopy, DataPtr, CopySize);

	OpcodePtr = DataPtr + CopySize;

	const TCHAR* TypeName = GPreshader2TypeNames[(int32)Type];
	const TCHAR* DimensionName = GPreshader2DimensionNames[Dimension];

	FString Result;
	Context.AppendUniformLocation(Type, Dimension, ResultOffset, 0, Result);
	Result.Append(TEXT(" = Constant({ "));

	for (int32 Index = 0; Index < Dimension; Index++)
	{
		if (Index)
		{
			Result.Append(TEXT(", "));
		}
		switch (Type)
		{
		case EPreshader2Type::Float:    Result.Appendf(TEXT("%ff"), AsFloat(DataCopy, 0, Index));  break;
		case EPreshader2Type::Integer:  Result.Appendf(TEXT("%d"), AsInt(DataCopy, 0, Index));  break;
		case EPreshader2Type::Double:
		case EPreshader2Type::LWC:		Result.Appendf(TEXT("%lf"), AsDouble(DataCopy, 0, Index));  break;
		}
	}
	Result.Appendf(TEXT(" })  %s%s"), TypeName, DimensionName);

	Context.Instructions.Add(Result);
	Context.MarkOffsetWritten(ResultOffset, Dimension, Type == EPreshader2Type::Double);
}

// Cut-and-paste from Evaluate, with print functions substituted -- see comments on the original macros for details.
#define PRESHADER2_UNARY_OP(OP_NAME, ALLOW_INTEGER) \
	case EPreshader2Opcode::OP_NAME:																																	\
		OpcodePtr += 2;									/* Skip to AOffset */																							\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */												\
		ResultOffset = FetchOffset(ResultSrc);																															\
		AOffset = FetchOffset(OpcodePtr);																																\
		Dimension = OpcodePtr[2];						/* Dimension value which may include extra payload */															\
		Type = (EPreshader2Type)(Dimension >> 6);																														\
		OpcodePtr += 3;																																					\
	case EPreshader2Opcode::OP_NAME ## _Reuse:																															\
		UnaryPrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset);																							\
		Dimension = Dimension & 7;						/* Dimension that's preserved across loop iterations, with payload removed */									\
		break;

#define PRESHADER2_UNARY_OP_CAST_REUSE(OP_NAME) \
	case EPreshader2Opcode::OP_NAME: [[fallthrough]];

#define PRESHADER2_UNARY_OP_CAST_REUSE_LAST(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																												\
		UnaryPrint(Context, Opcode, Type, Dimension | (((uint8)Opcode - (uint8)EPreshader2Opcode::Cast_Reuse) << 4), ResultOffset, AOffset);		\
		break;

#define PRESHADER2_UNARY_OP_CUSTOM(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																			\
		ResultOffset = FetchOffset(OpcodePtr);																	\
		AOffset = FetchOffset(OpcodePtr + 2);																	\
		Dimension = OpcodePtr[4];																				\
		OpcodePtr += 5;																							\
		Type = (EPreshader2Type)(Dimension >> 6);																\
		UnaryPrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset);									\
		break;

#define PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, SWAPPED_VAR) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		BinaryPrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);							\
		break;																												\
	case EPreshader2Opcode::OP_NAME ## _ConstReuse:																			\
		AInc = 1;																											\
		BInc = 1;																											\
		{ SWAPPED_VAR = 0; }																								\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _ConstReuseScalar:																	\
		AInc = 1;																											\
		BInc = 0;																											\
		{ SWAPPED_VAR = 0; }																								\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _Const:																				\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _ConstInPlace:	/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		Dimension = OpcodePtr[2];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		{ SWAPPED_VAR = (Dimension >> 3) & 1; }																				\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 3;																										\

#define PRESHADER2_BINARY_OP(OP_NAME, ALLOW_INTEGER) \
	PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, int32 SwappedIgnore)												\
	OP_NAME ## _ConstEvaluate:																								\
		BinaryPrintConst(Context, Opcode, Type, Dimension, ResultOffset, AOffset, OpcodePtr, AInc, BInc, 0);				\
		break;

#define PRESHADER2_BINARY_OP_NONCOMM(OP_NAME, ALLOW_INTEGER) \
	PRESHADER2_BINARY_OP_SHARED(OP_NAME, ALLOW_INTEGER, Swapped)															\
	OP_NAME ## _ConstEvaluate:																								\
		BinaryPrintConst(Context, Opcode, Type, Dimension, ResultOffset, AOffset, OpcodePtr, AInc, BInc, Swapped);			\
		break;																												\
	case EPreshader2Opcode::OP_NAME ## _ConstSwapReuse:																		\
		AInc = 1;																											\
		BInc = 1;																											\
		Swapped = 1;																										\
		goto OP_NAME ## _ConstEvaluate;																						\
	case EPreshader2Opcode::OP_NAME ## _ConstSwapReuseScalar:																\
		AInc = 1;																											\
		BInc = 0;																											\
		Swapped = 1;																										\
		goto OP_NAME ## _ConstEvaluate;

#define PRESHADER2_BINARY_OP_CUSTOM(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		ResultOffset = FetchOffset(OpcodePtr);																				\
		AOffset = FetchOffset(OpcodePtr + 2);																				\
		BOffset = FetchOffset(OpcodePtr + 4);																				\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		BInc = (Dimension >> 4) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
		BinaryPrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);							\
		break;

#define PRESHADER2_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME:																						\
		OpPrint(FOp ## OP_NAME(), Context, Opcode, OpcodePtr, Type, Dimension, ResultOffset);								\
		break;

#define PRESHADER2_LOGICAL_UNARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		Dimension = OpcodePtr[2];																							\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 3;																										\
	OP_NAME ## _Evaluate:																									\
		LogicalPrint(Context, Opcode, Dimension, ResultOffset, AOffset, 0, AInc, 0, true);									\
		Type = EPreshader2Type::Integer;																					\
		break;

#define PRESHADER2_LOGICAL_BINARY_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		LogicalPrint(Context, Opcode, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc, false);						\
		Type = EPreshader2Type::Integer;																					\
		break;

#define PRESHADER2_COMPARE_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		BOffset = FetchOffset(OpcodePtr);																					\
		OpcodePtr += 2;									/* Skip over BOffset */												\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		Dimension = OpcodePtr[4];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 5;																										\
	OP_NAME ## _Evaluate:																									\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		ComparePrint(Context, Opcode, Type, Dimension, ResultOffset, AOffset, BOffset, AInc, BInc);							\
		Type = EPreshader2Type::Integer;																					\
		break;

#define PRESHADER2_SELECT_OP(OP_NAME) \
	case EPreshader2Opcode::OP_NAME ## _Reuse:																				\
		ConditionOffset = FetchOffset(OpcodePtr);																			\
		BOffset = FetchOffset(OpcodePtr + 2);																				\
		OpcodePtr += 4;									/* Skip over ConditionOffset and BOffset */							\
		AInc = 1;																											\
		goto OP_NAME ## _Evaluate;																							\
	case EPreshader2Opcode::OP_NAME:																						\
		OpcodePtr += 2;									/* Skip to AOffset */												\
	case EPreshader2Opcode::OP_NAME ## _InPlace:		/* Otherwise AOffset pulled from same address as ResultOffset */	\
		ResultOffset = FetchOffset(ResultSrc);																				\
		AOffset = FetchOffset(OpcodePtr);																					\
		ConditionOffset = FetchOffset(OpcodePtr + 2);																		\
		BOffset = FetchOffset(OpcodePtr + 4);																				\
		Dimension = OpcodePtr[6];																							\
		Type = (EPreshader2Type)(Dimension >> 6);																			\
		AInc = (Dimension >> 5) & 1;																						\
		Dimension = Dimension & 7;																							\
		OpcodePtr += 7;																										\
	OP_NAME ## _Evaluate:																									\
		ConditionInc = (ConditionOffset >> 15) & 1;																			\
		ConditionOffset &= 0x7fff;																							\
		BInc = (BOffset >> 15) & 1;																							\
		BOffset &= 0x7fff;																									\
		SelectPrint(Context, Opcode, Type, Dimension, ResultOffset, ConditionOffset, AOffset, BOffset, ConditionInc, AInc, BInc);	\
		break;


void Print(const UE::Shader::FPreshaderData& Preshader, TConstArrayView<FPrintParameterInfo> ParameterMap, TArray<FString>& OutInstructions)
{
	FPrintContext Context(ParameterMap, Preshader.Names, Preshader.bPreFixup, OutInstructions);

	// Remaining code in this function verbatim copied from Evaluate (although macro definitions are different).
	const uint8* OpcodePtr = Preshader.Data.GetData();
	const uint8* OpcodeEnd = OpcodePtr + Preshader.Data.Num();

	// Variables that are preserved between loop iterations, for "Reuse" opcode variants
	EPreshader2Type Type = EPreshader2Type::Float;
	int32 Dimension = 0;
	int32 ResultOffset = 0;

	while (OpcodePtr < OpcodeEnd)
	{
		const EPreshader2Opcode Opcode = (EPreshader2Opcode)*OpcodePtr;
		OpcodePtr++;

		// When an operation is set to "reuse", the result offset from the previous loop iteration is used as both input and output.
		// Initialize these to the same, in case we hit that code path.
		int32 AOffset = ResultOffset;

		// When an operation is set to "in place", the result and first argument will both be fetched from the same address.
		// Store a copy of the original address before it gets advanced, in case we hit that code path.  These two statements
		// outside the switch statement avoid the need for extra branches for every switch case where fallthrough is used,
		// reducing code size.
		const uint8* ResultSrc = OpcodePtr;

		// Temporaries, to reduce clutter in the case statement macros
		int32 BOffset;
		int32 AInc;
		int32 BInc;
		int32 Swapped;
		int32 ConditionOffset;
		int32 ConditionInc;

		switch (Opcode)
		{
			#include "Shader/Preshader2Opcodes.inl"
		}
	}
}

#undef PRESHADER2_UNARY_OP
#undef PRESHADER2_BINARY_OP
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

#endif // WITH_EDITORONLY_DATA
