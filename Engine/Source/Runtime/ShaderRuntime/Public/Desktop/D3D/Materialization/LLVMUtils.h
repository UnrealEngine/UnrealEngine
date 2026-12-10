// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "GPUReshape/LLVM/LLVMHeader.h"
#include "GPUReshape/LLVM/LLVMBlock.h"
#include "GPUReshape/LLVM/LLVMBlockMetadata.h"

static uint32_t DecodeForward(uint32_t id) {
	return static_cast<uint32_t>(-static_cast<int32_t>(id));
}

static int64_t DecodeSigned(uint64_t value) {
	uint64_t shr = value >> 1;
	return (value & 0x1) ? -static_cast<int64_t>(shr) : static_cast<int64_t>(shr);
}

static uint64_t EncodeSigned(int64_t value) {
	int64_t shl = value << 1;
	return (value < 0) ? ((-shl) | 0x1) : shl;
}

struct FInflateCheck
{
	uint32 OperandOffset;
	int32 ParameterIndex;
	uint64_t Mask;
	uint64_t Limit;
};

struct FInflateCheckList
{
	LLVMAbbreviation* Abbreviation;
	int32 FirstCheck;
	int32 CheckCount;
	uint32 ArrayOperandOffset;
	int32 ArrayParameterIndex;
	uint64_t ArrayLimit;
};

static void InflateParameter(LLVMAbbreviation& Abbreviation, int32 ParameterIndex)
{
	LLVMAbbreviationParameter& Parameter = Abbreviation.parameters[ParameterIndex];
	Parameter.encoding = LLVMAbbreviationEncoding::VBR;
	constexpr uint64_t InflatedVBRWidth = 4;
	Parameter.value = InflatedVBRWidth;

	// The scan time shape no longer describes the parameters
	Abbreviation.Shape = LLVMAbbreviationShape::Generic;
}

static void BuildInflateCheckList(LLVMAbbreviation& Abbreviation, TArray<FInflateCheck, TArenaAllocator<>>& Checks, TArray<FInflateCheckList, TArenaAllocator<>>& Lists)
{
	FInflateCheckList& List = Lists.AddDefaulted_GetRef();
	List.Abbreviation = &Abbreviation;
	List.FirstCheck = Checks.Num();
	List.CheckCount = 0;
	List.ArrayOperandOffset = 0;
	List.ArrayParameterIndex = INDEX_NONE;
	List.ArrayLimit = 0;

	// Scalar parameters consume one operand each, the id literal none
	uint32 OperandOffset = 0;
	for (int32 ParamIndex = 1; ParamIndex < Abbreviation.parameters.Num(); ParamIndex++)
	{
		const LLVMAbbreviationParameter& Parameter = Abbreviation.parameters[ParamIndex];
		switch (Parameter.encoding)
		{
			case LLVMAbbreviationEncoding::Literal:
			{
				constexpr uint64_t LiteralMismatchLimit = 1;
				Checks.Add(FInflateCheck{OperandOffset, ParamIndex, Parameter.value, LiteralMismatchLimit});
				List.CheckCount++;
				OperandOffset++;
				break;
			}
			case LLVMAbbreviationEncoding::Fixed:
			{
				Checks.Add(FInflateCheck{OperandOffset, ParamIndex, 0, 1ull << Parameter.value});
				List.CheckCount++;
				OperandOffset++;
				break;
			}
			case LLVMAbbreviationEncoding::VBR:
			case LLVMAbbreviationEncoding::Char6:
			{
				OperandOffset++;
				break;
			}
			case LLVMAbbreviationEncoding::Array:
			{
				const int32 ElementIndex = ParamIndex + 1;
				if (ElementIndex < Abbreviation.parameters.Num() && 
					Abbreviation.parameters[ElementIndex].encoding == LLVMAbbreviationEncoding::Fixed)
				{
					List.ArrayOperandOffset = OperandOffset;
					List.ArrayParameterIndex = ElementIndex;
					List.ArrayLimit = 1ull << Abbreviation.parameters[ElementIndex].value;
				}
				return;
			}
			default:
			{
				return;
			}
		}
	}
}

static void RemoveInflateCheck(TArray<FInflateCheck, TArenaAllocator<>>& Checks, FInflateCheckList& List, int32 Index)
{
	for (int32 k = Index + 1; k < List.CheckCount; k++)
	{
		Checks[List.FirstCheck + k - 1] = Checks[List.FirstCheck + k];
	}

	List.CheckCount--;
}

static void InflateRecordAbbreviation(const LLVMRecord& Record, TArray<FInflateCheck, TArenaAllocator<>>& Checks, FInflateCheckList& List)
{
	// Ordered by operand offset
	for (int32 CheckIndex = 0; CheckIndex < List.CheckCount;)
	{
		const FInflateCheck& Check = Checks[List.FirstCheck + CheckIndex];
		if (Check.OperandOffset >= Record.opCount)
		{
			break;
		}

		if ((Record.ops[Check.OperandOffset] ^ Check.Mask) < Check.Limit)
		{
			CheckIndex++;
			continue;
		}

		InflateParameter(*List.Abbreviation, Check.ParameterIndex);
		RemoveInflateCheck(Checks, List, CheckIndex);
	}

	// Fixed array elements
	if (List.ArrayParameterIndex == INDEX_NONE)
	{
		return;
	}

	// Handle array elements
	for (uint32 ArrayOffset = List.ArrayOperandOffset; ArrayOffset < Record.opCount; ArrayOffset++)
	{
		if (Record.ops[ArrayOffset] >= List.ArrayLimit)
		{
			InflateParameter(*List.Abbreviation, List.ArrayParameterIndex);
			List.ArrayParameterIndex = INDEX_NONE;
			break;
		}
	}
}

static void InflateAbbreviations(LLVMBlock* Block)
{
	const int32 MetadataCount = Block->metadata ? Block->metadata->abbreviations.Num() : 0;
	const int32 LocalCount = Block->abbreviations.Num();

	TArray<FInflateCheck, TArenaAllocator<>> Checks;
	TArray<FInflateCheckList, TArenaAllocator<>> Lists;

	constexpr int32 ReservedChecksPerAbbreviation = 4;
	Checks.Reserve((MetadataCount + LocalCount) * ReservedChecksPerAbbreviation);
	Lists.Reserve(MetadataCount + LocalCount);

	// Optional metadata block
	for (int32 i = 0; i < MetadataCount; i++)
	{
		BuildInflateCheckList(Block->metadata->abbreviations[i], Checks, Lists);
	}

	// Actual abbreviations
	for (int32 i = 0; i < LocalCount; i++)
	{
		BuildInflateCheckList(Block->abbreviations[i], Checks, Lists);
	}

	// Inflate all relevant records
	for (const LLVMRecord& Record : Block->records)
	{
		if (Record.abbreviation.type != LLVMRecordAbbreviationType::None)
		{
			const int32 ListBase = Record.abbreviation.type == LLVMRecordAbbreviationType::BlockLocal ? MetadataCount : 0;
			InflateRecordAbbreviation(Record, Checks, Lists[ListBase + static_cast<int32>(Record.abbreviation.abbreviationId)]);
		}
	}
}
