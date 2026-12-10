// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GlobalShader.h"
#include "MaterialCache/MaterialCache.h"
#include "RenderGraphResources.h"
#include "ShaderParameterStruct.h"
#include "ShaderPrintParameters.h"

BEGIN_SHADER_PARAMETER_STRUCT(FMaterialCacheGlobalFieldGridBuildParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, InstanceClaims)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, InstanceIdentities)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, InstancePlacements)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int4>, CellCoords)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, CellRanges)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, CellCandidates)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, HostCells)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldMomentsBlocks)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldMoments)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, FieldOccupancyMips)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, FieldLeafSlots)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, WalkList)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, Records)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, RecordMeta)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RecordChildren)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, RecordSlots)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RecordArrivals)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Nodes)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, Contests)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, Leaves)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, Cells)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Counters)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, IndirectArgs)
	SHADER_PARAMETER(FIntVector, OriginCell)
	SHADER_PARAMETER(uint32, Resolution)
	SHADER_PARAMETER(uint32, Levels)
	SHADER_PARAMETER(uint32, Depth)
	SHADER_PARAMETER(uint32, CellCount)
	SHADER_PARAMETER(uint32, HostCellCount)
	SHADER_PARAMETER(uint32, WalkCapacity)
	SHADER_PARAMETER(uint32, RecordCapacity)
	SHADER_PARAMETER(uint32, WalkReadSlot)
	SHADER_PARAMETER(uint32, WalkEndSlot)
	SHADER_PARAMETER(uint32, NodeCapacity)
	SHADER_PARAMETER(uint32, ContestCapacity)
	SHADER_PARAMETER(uint32, LeafCapacity)
	SHADER_PARAMETER(uint32, CountSlot)
	SHADER_PARAMETER(uint32, CountClamp)
	SHADER_PARAMETER(uint32, CountBias)
	SHADER_PARAMETER(uint32, TotalSlot)
	SHADER_PARAMETER(uint32, BaseInSlot)
	SHADER_PARAMETER(uint32, ArgSlot)
	SHADER_PARAMETER(uint32, ElementsPerGroup)
	SHADER_PARAMETER(float, CellSize)
	SHADER_PARAMETER(uint32, bContest)
	SHADER_PARAMETER(uint32, bFullRebuild)
	RDG_BUFFER_ACCESS(IndirectArgsBuffer, ERHIAccess::IndirectArgs)
END_SHADER_PARAMETER_STRUCT()

class FMaterialCacheGlobalFieldGridBuildShader : public FGlobalShader
{
public:
	using FParameters = FMaterialCacheGlobalFieldGridBuildParameters;

	FMaterialCacheGlobalFieldGridBuildShader() = default;

	FMaterialCacheGlobalFieldGridBuildShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMaterialCacheSupported(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}
};

#define MATERIAL_CACHE_GLOBAL_FIELD_GRID_BUILD_SHADER(Name) \
	class Name : public FMaterialCacheGlobalFieldGridBuildShader \
	{ \
	public: \
		DECLARE_GLOBAL_SHADER(Name); \
		SHADER_USE_PARAMETER_STRUCT(Name, FMaterialCacheGlobalFieldGridBuildShader); \
	}

MATERIAL_CACHE_GLOBAL_FIELD_GRID_BUILD_SHADER(FMaterialCacheGlobalFieldGridBeginCS);
MATERIAL_CACHE_GLOBAL_FIELD_GRID_BUILD_SHADER(FMaterialCacheGlobalFieldGridArgsCS);
MATERIAL_CACHE_GLOBAL_FIELD_GRID_BUILD_SHADER(FMaterialCacheGlobalFieldGridHostCellsCS);

class FMaterialCacheGlobalFieldGridWalkCS : public FMaterialCacheGlobalFieldGridBuildShader
{
public:
	DECLARE_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridWalkCS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheGlobalFieldGridWalkCS, FMaterialCacheGlobalFieldGridBuildShader);

	class FBoundaryTest : SHADER_PERMUTATION_BOOL("BOUNDARY_TEST");
	using FPermutationDomain = TShaderPermutationDomain<FBoundaryTest>;
};

class FMaterialCacheGlobalFieldGridBuildRecordsCS : public FMaterialCacheGlobalFieldGridBuildShader
{
public:
	DECLARE_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridBuildRecordsCS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheGlobalFieldGridBuildRecordsCS, FMaterialCacheGlobalFieldGridBuildShader);

	class FFisherContest : SHADER_PERMUTATION_BOOL("FISHER_CONTEST");

	class FShareWave : SHADER_PERMUTATION_SPARSE_INT("MATERIAL_CACHE_GLOBAL_GRID_SHARE_WAVE", 0, 32, 64);
	using FPermutationDomain = TShaderPermutationDomain<FFisherContest, FShareWave>;
};

#undef MATERIAL_CACHE_GLOBAL_FIELD_GRID_BUILD_SHADER

BEGIN_SHADER_PARAMETER_STRUCT(FMaterialCacheGlobalFieldGridPrintStatsParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrint)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Counters)
	SHADER_PARAMETER(uint32, Levels)
	SHADER_PARAMETER(uint32, CellCount)
	SHADER_PARAMETER(uint32, HostCellCount)
	SHADER_PARAMETER(uint32, PlacementCount)
	SHADER_PARAMETER(uint32, InstanceCount)
	SHADER_PARAMETER(uint32, CandidateCount)
	SHADER_PARAMETER(uint32, WalkCapacity)
	SHADER_PARAMETER(uint32, NodeCapacity)
	SHADER_PARAMETER(uint32, ContestCapacity)
	SHADER_PARAMETER(uint32, LeafCapacity)
END_SHADER_PARAMETER_STRUCT()

class FMaterialCacheGlobalFieldGridPrintStatsCS : public FGlobalShader
{
public:
	using FParameters = FMaterialCacheGlobalFieldGridPrintStatsParameters;

	DECLARE_GLOBAL_SHADER(FMaterialCacheGlobalFieldGridPrintStatsCS);
	SHADER_USE_PARAMETER_STRUCT(FMaterialCacheGlobalFieldGridPrintStatsCS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsMaterialCacheSupported(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6) && ShaderPrint::IsSupported(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		ShaderPrint::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};
