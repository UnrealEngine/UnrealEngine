// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "D3D/ShaderRuntimeMaterializerDXIL.h"
#include "D3D/Materialization/LLVMTableHandler.h"
#include "D3D/Materialization/LLVMUtils.h"
#include "GPUReshape/LLVM/LLVMBitStreamReader.h"
#include "GPUReshape/LLVM/LLVMBitStreamWriter.h"
#include "GPUReshape/LLVM/LLVMBlock.h"
#include "GPUReshape/LibCommon/ArenaAllocator.h"
#include "GPUReshape/LibCommon/LinearBlockAllocator.h"
#include "ShaderRuntimeModulePermutingDXIL.h"

/** Unique identifier for the canonical header record */
static constexpr uint32 CanonicalGenericHeaderRecordId = 318372;

enum class EMaterializationValueType
{
	/** The value has been canonicalized, and removed from the module */
	Canonical,
	
	/** The value has not been canonicalized, and remains part of the module */
	Runtime
};

struct FMaterializationValue
{
	/** Type of this value */
	EMaterializationValueType Type{};
	
	/** Owning bucket depends on Type */
	uint32 ValueIndex{UINT32_MAX};
};

struct FMaterializationUnresolvedOperand
{
	/** Source record */
	LLVMRecord* Record = nullptr;
	
	/** Operand offset we're concerned with */
	uint32_t RecordOffset = 0;

	/** Indexing anchors */
	uint32_t Anchor = 0;
	uint32_t AnchorDemat = 0;
	
	/** Is this using signed rotations? */
	bool bIsSigned = false;

	/** Whether a forward reference carries its type */
	bool bWithType = false;

	/** Sidecar instruction the operand belongs to, none without a sidecar */
	int32 SidecarInstruction = INDEX_NONE;
};

struct FMaterializationValueHeads
{
	/** Local head of the inline values */
	uint32_t DematerializedValueAllocator = 0;
	
	/** Max number of inline values */
	uint32_t MaxDematerializedValueAllocator = 0;
	
	/** Local head of the materialized module */
	uint32_t LinearValueAllocator = 0;
	
	/** Local head of intermediate canonical indices */
	uint32_t LinearCanonicalAllocator = 0;
	
	/** The current bias used to differentiate local value indexing from canonical value indexing */
	uint32 CanonicalBias = 0;
};

struct FMaterializationTableContext
{
	/** Assigned block for emitting */
	LLVMBlock* EmitterBlock = nullptr;
	
	/** Inlined (i.e., not de-materialized) records to materialized ids */
	TArray<uint32, TArenaAllocator<>> InlineToLocalIds;
	
	/** Canonical indices to materialized ids */
	TArray<uint32, TArenaAllocator<>> CanonicalToLocalIds;
	
	/** All heads used for indexing */
	FMaterializationValueHeads ValueHeads;
	
	/** Inline value remapping, i.e., de-materialized value indexing -> materialized value indexing */
	TArray<uint32, TArenaAllocator<>> ValueRemap;

	/** Canonical value remapping, i.e., materialized canonical indices -> materialized value indexing */
	TArray<uint32, TArenaAllocator<>> CanonicalRemap;

	/** All pending resolves */
	TArray<FMaterializationUnresolvedOperand, TArenaAllocator<>> UnresolvedOperands;
	TArray<FMaterializationUnresolvedOperand, TArenaAllocator<>> UnresolvedAbsoluteOperands;
};

struct FMaterializationTypeTableContext : FMaterializationTableContext
{
	/** Mask representing which types that "value carry", i.e., whose dependent records will conditionally allocate a value from */
	TBitArray<> TypeValueCarryMask;

	/** Parameter count per type */
	TArray<uint32> TypeParameterCounts;
};

struct FMaterializationValueTableContext : FMaterializationTableContext
{	
	/** Last canonical type used for emitting */
	uint32 LastCanonicalType = UINT32_MAX;
};

struct FModuleMaterializationContext
{
	/** Canonical table being materialized from */
	FShaderRuntimeMaterializerDXIL::FCanonicalTable* Table = nullptr;
    
	/** Shared allocator for records */
	LinearBlockAllocator<sizeof(uint64_t) * 4096u> RecordAllocator{FBitcodeArena::Get()};
	
	/** Child tables */
	FMaterializationTypeTableContext  TypeTable;
	FMaterializationValueTableContext ValueTable;
	FMaterializationTableContext      MetaTable;
	FMaterializationTableContext      KindTable;
	
	/** All globals pending resolves */
	TArray<FMaterializationUnresolvedOperand, TArenaAllocator<>> UnresolvedGlobals;

	/** Parameter count per function body */
	TArray<uint32> FunctionBodyParameterCounts;

	/** Dematerialized parameter base per function body */
	TArray<uint32> FunctionBodyParameterBases;

	/** Function bodies stitched so far */
	int32 StitchedFunctionBodies = 0;

	/** Operand classification recorded for the exact layout, null when not needed */
	FPermuteSidecar* Sidecar = nullptr;

	/** Sidecar instruction being stitched, none outside instruction records */
	int32 SidecarInstruction = INDEX_NONE;

	/** The same instruction, null outside instruction records */
	FPermuteInstruction* SidecarCurrent = nullptr;

	/** First instruction value id of the body being stitched */
	uint32 SidecarInstructionBase = 0;
};

template<typename A>
static void UnpackOperandRange(TConstArrayView<uint8> BitRange, TArray<uint64_t, A>& Operands)
{
	LLVMBitStreamReader Reader(BitRange.GetData(), BitRange.Num());
	
	int32 Count = Reader.VBR<uint32>(4);
	Operands.SetNumUninitialized(Count);
	
	for (int32 Index = 0; Index < Count; Index++)
	{
		Operands[Index] = Reader.VBR<uint64_t>(6);
	}
}

static void UnpackOperandRange(TConstArrayView<uint8> BitRange, uint64_t* Operands)
{
	LLVMBitStreamReader Reader(BitRange.GetData(), BitRange.Num());
	
	int32 Count = Reader.VBR<uint32>(4);
	
	for (int32 Index = 0; Index < Count; Index++)
	{
		Operands[Index] = Reader.VBR<uint64_t>(6);
	}
}

namespace Indexing
{
	template<typename T>
	static bool IsCanonical(T& Context, uint64_t Index)
	{
		// We basically reserve a small post-value window, but do not intersect with the forward references
		// TODO: Really, this can be encoded in the function header record
		return Index >= Context.ValueHeads.CanonicalBias && Index < UINT32_MAX / 2;
	}

	template<typename T>
	static uint64_t GetCanonicalIndex(T& Context, uint64_t Index)
	{
		checkSlow(Index >= Context.ValueHeads.CanonicalBias);
		return Index - Context.ValueHeads.CanonicalBias;
	}
}
