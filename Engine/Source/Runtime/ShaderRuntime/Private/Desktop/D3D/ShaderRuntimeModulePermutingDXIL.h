// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GPUReshape/LibCommon/ArenaAllocator.h"

struct LLVMBlock;

template<typename T>
using TPermuteArray = TArray<T, TArenaAllocator<>>;

inline constexpr int32 GPermuteMaskOps = 32;

enum class EPermuteOperand : uint32
{
	Literal,
	Type,
	Value,
	ValueNoType,
	SignedValue,
	AbsoluteValue
};

struct FPermuteOperand
{
	/** Value id or type id, zero for a literal */
	uint32 Value : 28;

	/** Operand class */
	EPermuteOperand Kind : 3;

	/** Whether a value operand was forward and carried its type */
	uint32 bForward : 1;
};

struct FPermuteInstruction
{
	/** First operand in the pool */
	uint64 OperandOffset : 32 = 0;

	/** Operand count */
	uint64 OperandCount : 16 = 0;

	/** Function record id */
	uint64 Id : 10 = 0;

	/** Whether the instruction produces a value */
	uint64 bHasValue : 1 = 0;

	/** Whether the operand count exceeds the mask width */
	uint64 bWideOps : 1 = 0;

	/** Whether an operand beyond the mask width changes under the permutation */
	uint64 bWideRewrite : 1 = 0;

	/** Operands that are module constants */
	uint32 ConstantMask = 0;

	/** Value operands defined after this instruction */
	uint32 ForwardMask = 0;

	/** Operands that change under the permutation */
	uint32 RewriteMask = 0;

	/** Result type in current ids */
	uint32 ResultType = 0;
};

struct FPermuteSidecar
{
	/** Operands of every instruction, in record order */
	TPermuteArray<FPermuteOperand> Operands;

	/** Instructions of every body, in record order */
	TPermuteArray<FPermuteInstruction> Instructions;

	/** First instruction of each body */
	TPermuteArray<int32> BodyStart;

	/** Instructions recorded so far */
	int32 InstructionCount = 0;

	/** Operands recorded so far */
	int32 OperandCount = 0;

	/** Module values before the constants */
	uint32 ModuleValueCount = 0;

	/** One past the last module constant */
	uint32 ConstantEnd = 0;
};

FORCEINLINE FPermuteOperand MakePermuteOperand(uint32 Value, EPermuteOperand Kind, bool bForward)
{
	FPermuteOperand Operand;
	Operand.Value = Value;
	Operand.Kind = Kind;
	Operand.bForward = bForward;

	return Operand;
}

struct FShaderRuntimeModulePermutingDXIL
{
	static bool Permute(LLVMBlock& Root, FPermuteSidecar& Sidecar);
};
