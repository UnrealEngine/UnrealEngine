// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ShaderRuntimeMaterializerDXILInternal.h"
#include "Materialization/LLVMClusterCommon.h"
#include "Materialization/LLVMClusterTable.h"
#include "Materialization/LLVMClusterTiling.h"
#include "GPUReshape/DXBC/DXBCPhysicalBlockScan.h"
#include "GPUReshape/LibCommon/ArenaAllocator.h"

class FShaderRuntimeClusteringDXIL
{
public:
	static bool IsClustered(const LLVMBlock& Block);

	static bool ClusterFunctionBlock(LLVMBlock& Block, const FLLVMClusterTable& Table, const FClusterNumbering& Numbering, bool bByteAlignedRecords);

	static bool ExpandFunctionBlock(LLVMBlock& Block, const FLLVMClusterTable& Table, const FClusterExpandContext& Expand);

	static bool VerifyFunctionBlock(const TArray<LLVMRecord, TArenaAllocator<>>& OriginalRecords, const TArray<LLVMBlockElement, TArenaAllocator<>>& OriginalElements, const LLVMBlock& Clustered, const FLLVMClusterTable& Table, uint32 TypeBias);

	static void DedupeParts(DXBCPhysicalBlockScan& Scan, const FLLVMClusterTable& Table);

	static void RestoreParts(DXBCPhysicalBlockScan& Scan, const FLLVMClusterTable& Table);

	static uint32 EstimateRecordBits(const LLVMBlock& Block, const LLVMRecord& Record);

	static bool IsInstructionRecord(uint32 Id);

	static uint64 HashPart(const DXBCPhysicalBlock& Block);
};

#if WITH_EDITORONLY_DATA

struct FClusterCensusShape
{
	/** Occurrences across the sample */
	uint32 Count = 0;

	/** Estimated encoded bytes summed over all occurrences */
	uint64 InlineBytesTotal = 0;

	/** Template bytes */
	uint32 Cost = 0;

	/** External value ports */
	uint8 Externals = 0;

	/** Instructions */
	uint8 Length = 0;
};

struct FClusterCensusPart
{
	/** Occurrences across the sample */
	uint32 Count = 0;

	/** Container part type */
	uint32 FourCC = 0;

	/** Part bytes */
	TArray<uint8> Bytes;
};

struct FLLVMClusterCensus
{
	/** Template hash -> occurrence stats */
	TMap<uint64, FClusterCensusShape> Shapes;

	/** Part hash -> occurrence stats */
	TMap<uint64, FClusterCensusPart> Parts;

	/** Rank -> template of an admitted shape */
	TMap<uint32, TArray<uint8>> Templates;

	/** Previous rank << 32 | next rank -> count */
	TMap<uint64, uint32> Bigrams;

	/** Rank << 16 | slot << 8 | code -> count */
	TMap<uint64, uint32> SlotCodes;

	/** Modules surveyed */
	uint64 ModuleCount = 0;

	/** Instructions surveyed */
	uint64 InstructionCount = 0;

	/** Instructions covered by tiles */
	uint64 TiledInstructions = 0;

	/** Rank -> estimated bytes saved over the sample at selection */
	TArray<int64> ShapeSavings;

};

class FShaderRuntimeShapeCensusDXIL
{
public:
	static void SurveyFunction(const LLVMBlock& Block, const FLLVMClusterTable& Committed, FLLVMClusterCensus& Worker, const FClusterNumbering& Numbering, bool bByteAlignedRecords);

	static void SurveyParts(DXBCPhysicalBlockScan& Scan, FLLVMClusterCensus& Worker);

	static void Merge(FLLVMClusterCensus& Dest, const FLLVMClusterCensus& Source);

	static void Select(FLLVMClusterTable& Dest, const FLLVMClusterCensus& Source, int64 ShapeBudgetBytes, int64 PartsBudgetBytes, float MinGain);

	static void Commit(FLLVMClusterTable& Table, int64 ShapeBudgetBytes);

	static void Describe(const FLLVMClusterTable& Table, FStringBuilderBase& Builder);
};

#endif // WITH_EDITORONLY_DATA
