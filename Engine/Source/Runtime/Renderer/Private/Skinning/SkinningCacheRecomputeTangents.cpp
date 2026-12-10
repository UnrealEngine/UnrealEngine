// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheRecomputeTangents.h"
#include "ComponentRecreateRenderStateContext.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"
#include "Skinning/SkinningCacheSkinPass.h"
#include "SkinningCacheDefinitions.h"

namespace UE::SkinningCache::RecomputeTangents
{
	constexpr uint32 ThreadGroupSize = 256;
	constexpr uint32 ScanThreadGroupSize = 1024;

	static void RecreateRenderState(IConsoleVariable* Variable)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}
}

static int32 GSkinningCacheRecomputeTangents = 2;
static FAutoConsoleVariableRef CVarSkinningCacheRecomputeTangents(
	TEXT("r.Skinning.Cache.RecomputeTangents"),
	GSkinningCacheRecomputeTangents,
	TEXT("Recomputes the tangents of skinning cache entries from their skinned triangles.\n")
	TEXT(" 0: off\n")
	TEXT(" 1: all sections\n")
	TEXT(" 2: sections with Recompute Tangents enabled (default)"),
	FConsoleVariableDelegate::CreateStatic(&UE::SkinningCache::RecomputeTangents::RecreateRenderState),
	ECVF_RenderThreadSafe);

static int32 GSkinningCacheRecomputeTangentsUseDuplicatedVertices = 1;
static FAutoConsoleVariableRef CVarSkinningCacheRecomputeTangentsUseDuplicatedVertices(
	TEXT("r.Skinning.Cache.RecomputeTangents.UseDuplicatedVertices"),
	GSkinningCacheRecomputeTangentsUseDuplicatedVertices,
	TEXT("Vertices split at UV or normal seams share the normal of their duplicates when the mesh stores them (default 1)."),
	FConsoleVariableDelegate::CreateStatic(&UE::SkinningCache::RecomputeTangents::RecreateRenderState),
	ECVF_RenderThreadSafe);

class FSkinningCacheCountAdjacencyCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningCacheCountAdjacencyCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheCountAdjacencyCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_SRV(Buffer<uint>, Indices)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Adjacency)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Cursors)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER(uint32, NumTriangles)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::SkinningCache::IsRecomputeTangentsAvailable(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), UE::SkinningCache::RecomputeTangents::ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("SCAN_THREADGROUP_SIZE"), UE::SkinningCache::RecomputeTangents::ScanThreadGroupSize);
	}
};

class FSkinningCacheScanAdjacencyCS : public FSkinningCacheCountAdjacencyCS
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningCacheScanAdjacencyCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheScanAdjacencyCS, FSkinningCacheCountAdjacencyCS);
};

class FSkinningCacheFillAdjacencyCS : public FSkinningCacheCountAdjacencyCS
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningCacheFillAdjacencyCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheFillAdjacencyCS, FSkinningCacheCountAdjacencyCS);
};

class FSkinningCacheSortAdjacencyCS : public FSkinningCacheCountAdjacencyCS
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningCacheSortAdjacencyCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheSortAdjacencyCS, FSkinningCacheCountAdjacencyCS);
};

class FSkinningCacheGatherTangentsCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningCacheGatherTangentsCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheGatherTangentsCS, FGlobalShader);

	static constexpr uint32 ThreadGroupSize = UE::SkinningCache::SkinThreadGroupSize;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_SRV(StructuredBuffer<uint>, SlotWrites)
		SHADER_PARAMETER_SRV(Buffer<float4>, SourceTangents)
		SHADER_PARAMETER_SRV(Buffer<uint>, Indices)
		SHADER_PARAMETER_SRV(Buffer<float2>, TexCoords)
		SHADER_PARAMETER_SRV(Buffer<float4>, Colors)
		SHADER_PARAMETER_SRV(Buffer<uint>, Adjacency)
		SHADER_PARAMETER_SRV(Buffer<uint>, DuplicatedVertices)
		SHADER_PARAMETER_SRV(Buffer<uint>, DuplicatedVertexRanges)
		SHADER_PARAMETER_UAV(RWByteAddressBuffer, OutVertices)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER(uint32, FirstSlotWrite)
		SHADER_PARAMETER(uint32, NumPoseBytes)
		SHADER_PARAMETER(uint32, bHasHighPrecisionTangents)
		SHADER_PARAMETER(uint32, FirstVertex)
		SHADER_PARAMETER(uint32, NumSectionVertices)
		SHADER_PARAMETER(uint32, FirstLocalVertex)
		SHADER_PARAMETER(uint32, FirstTriangle)
		SHADER_PARAMETER(uint32, NumTriangles)
		SHADER_PARAMETER(uint32, NumTexCoords)
		SHADER_PARAMETER(uint32, ColorMaskChannel)
		SHADER_PARAMETER(uint32, bMergesDuplicates)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::SkinningCache::IsRecomputeTangentsAvailable(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

BEGIN_SHADER_PARAMETER_STRUCT(FSkinningCacheGatherTangentsPassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SlotWrites)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutVertices)
	RDG_BUFFER_ACCESS_ARRAY(BuiltAdjacencies)
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_GLOBAL_SHADER(FSkinningCacheGatherTangentsCS, "/Engine/Private/Skinning/SkinningCacheGatherTangents.usf", "SkinningCacheGatherTangentsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSkinningCacheCountAdjacencyCS, "/Engine/Private/Skinning/SkinningCacheRecomputeTangents.usf", "CountAdjacencyCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSkinningCacheScanAdjacencyCS, "/Engine/Private/Skinning/SkinningCacheRecomputeTangents.usf", "ScanAdjacencyCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSkinningCacheFillAdjacencyCS, "/Engine/Private/Skinning/SkinningCacheRecomputeTangents.usf", "FillAdjacencyCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSkinningCacheSortAdjacencyCS, "/Engine/Private/Skinning/SkinningCacheRecomputeTangents.usf", "SortAdjacencyCS", SF_Compute);

UE::SkinningCache::RecomputeTangents::FConfig UE::SkinningCache::RecomputeTangents::ReadConfig()
{
	FConfig Config;
	if (GSkinningCacheRecomputeTangents == 1)
	{
		Config.Mode = EMode::AllSections;
	}
	else if (GSkinningCacheRecomputeTangents == 2)
	{
		Config.Mode = EMode::FlaggedSections;
	}

	Config.bIsDuplicateMergingEnabled = GSkinningCacheRecomputeTangentsUseDuplicatedVertices != 0;
	return Config;
}

UE::SkinningCache::RecomputeTangents::EMode UE::SkinningCache::RecomputeTangents::SelectMode(EMode ConfiguredMode, bool bIsRecomputeTangentsAvailable)
{
	return bIsRecomputeTangentsAvailable ? ConfiguredMode : EMode::Off;
}

static bool BlendsWithColor(ESkinVertexColorChannel Channel)
{
	return Channel <= ESkinVertexColorChannel::Blue;
}

bool UE::SkinningCache::RecomputeTangents::IsSectionRecomputed(EMode Mode, const FSection& Section)
{
	if (Mode == EMode::Off || Section.NumTriangles == 0)
	{
		return false;
	}

	return (Mode == EMode::AllSections) || Section.bIsFlagged;
}

const FColorVertexBuffer& UE::SkinningCache::RecomputeTangents::SelectColors(EMode Mode, const FSkeletalMeshLODRenderData& LODData, const FColorVertexBuffer& DrawColors)
{
	const FColorVertexBuffer& LODColors = LODData.StaticVertexBuffers.ColorVertexBuffer;
	if (&DrawColors == &LODColors)
	{
		return LODColors;
	}

	for (const FSkelMeshRenderSection& RenderSection : LODData.RenderSections)
	{
		const FSection Section =
		{
			  .NumTriangles = RenderSection.bDisabled ? 0 : RenderSection.NumTriangles
			, .bIsFlagged = RenderSection.bRecomputeTangent
		};

		if (IsSectionRecomputed(Mode, Section) && BlendsWithColor(RenderSection.RecomputeTangentsVertexMaskChannel))
		{
			return DrawColors;
		}
	}

	return LODColors;
}

UE::SkinningCache::RecomputeTangents::FSource UE::SkinningCache::RecomputeTangents::MakeSource(const FSkeletalMeshLODRenderData& LODData, const FColorVertexBuffer& Colors)
{
	const FRawStaticIndexBuffer16or32Interface* IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();
	const FStaticMeshVertexBuffer& StaticMeshVertexBuffer = LODData.StaticVertexBuffers.StaticMeshVertexBuffer;

	FSource Source;
	Source.Indices = IndexBuffer ? IndexBuffer->GetSRV() : nullptr;
	Source.TexCoords = StaticMeshVertexBuffer.GetTexCoordsSRV();
	Source.NumVertices = LODData.GetNumVertices();
	Source.Colors = (Colors.GetNumVertices() == Source.NumVertices) ? Colors.GetColorComponentsSRV() : nullptr;
	Source.NumTriangles = IndexBuffer ? uint32(IndexBuffer->Num()) / 3 : 0;
	Source.NumTexCoords = StaticMeshVertexBuffer.GetNumTexCoords();

	if (!Source.Indices || !Source.TexCoords || Source.NumTriangles == 0)
	{
		return Source;
	}

	Source.Sections.Reserve(LODData.RenderSections.Num());
	for (const FSkelMeshRenderSection& RenderSection : LODData.RenderSections)
	{
		const FDuplicatedVerticesBuffer& Duplicates = RenderSection.DuplicatedVerticesBuffer;
		FRHIShaderResourceView* DuplicatedVertices = Duplicates.DuplicatedVerticesIndexBuffer.VertexBufferSRV.GetReference();
		FRHIShaderResourceView* DuplicatedVertexRanges = Duplicates.LengthAndIndexDuplicatedVerticesIndexBuffer.VertexBufferSRV.GetReference();
		const bool bHasDuplicatedVertices = DuplicatedVertices && DuplicatedVertexRanges;

		Source.Sections.Add(
		{
			  .DuplicatedVertices = DuplicatedVertices
			, .DuplicatedVertexRanges = DuplicatedVertexRanges
			, .FirstIndex = RenderSection.BaseIndex
			, .NumTriangles = RenderSection.bDisabled ? 0 : RenderSection.NumTriangles
			, .FirstVertex = RenderSection.BaseVertexIndex
			, .NumVertices = RenderSection.NumVertices
			, .ColorMaskChannel = uint8(RenderSection.RecomputeTangentsVertexMaskChannel)
			, .bIsFlagged = RenderSection.bRecomputeTangent
			, .bHasDuplicatedVertices = bHasDuplicatedVertices
		});
	}

	return Source;
}

void UE::SkinningCache::RecomputeTangents::AddGatherPass(
	FRDGBuilder& GraphBuilder,
	ERDGPassFlags PassFlags,
	const TArray<FGatherDispatch, SceneRenderingAllocator>& GatherDispatches,
	TConstArrayView<FRDGBufferRef> BuiltAdjacencies,
	FRDGBufferRef SlotWrites,
	FRDGBufferRef Output)
{
	FSkinningCacheGatherTangentsPassParameters* PassParameters = GraphBuilder.AllocParameters<FSkinningCacheGatherTangentsPassParameters>();
	PassParameters->SlotWrites = GraphBuilder.CreateSRV(SlotWrites);
	PassParameters->OutVertices = GraphBuilder.CreateUAV(Output);

	for (FRDGBufferRef Adjacency : BuiltAdjacencies)
	{
		PassParameters->BuiltAdjacencies.Emplace(Adjacency, ERHIAccess::SRVCompute);
	}

	TShaderMapRef<FSkinningCacheGatherTangentsCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const uint32 MaxSlotWritesPerDispatch = uint32(GRHIMaxDispatchThreadGroupsPerDimension.Y);
	const uint32 MaxVerticesPerDispatch = GetMaxDispatchThreads(FSkinningCacheGatherTangentsCS::ThreadGroupSize);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("GatherTangents"),
		PassParameters,
		PassFlags,
		[PassParameters, ComputeShader, &GatherDispatches, MaxSlotWritesPerDispatch, MaxVerticesPerDispatch](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
	{
		FSkinningCacheGatherTangentsCS::FParameters Parameters;
		Parameters.SlotWrites = PassParameters->SlotWrites->GetRHI();
		Parameters.OutVertices = PassParameters->OutVertices->GetRHI();

		for (const FGatherDispatch& GatherDispatch : GatherDispatches)
		{
			const FSection& Section = GatherDispatch.Section;
			FRHIShaderResourceView* AdjacencyView = GatherDispatch.Adjacency->View.GetReference();
			if (!ensure(AdjacencyView))
			{
				continue;
			}

			FRHIShaderResourceView* DuplicatedVertices = GatherDispatch.bIsMergingDuplicates ? Section.DuplicatedVertices : AdjacencyView;
			FRHIShaderResourceView* DuplicatedVertexRanges = GatherDispatch.bIsMergingDuplicates ? Section.DuplicatedVertexRanges : AdjacencyView;
			const bool bBlendsWithColor = GatherDispatch.Colors && BlendsWithColor(ESkinVertexColorChannel(Section.ColorMaskChannel));

			Parameters.SourceTangents = GatherDispatch.SourceTangents;
			Parameters.Indices = GatherDispatch.Indices;
			Parameters.TexCoords = GatherDispatch.TexCoords;
			Parameters.Colors = bBlendsWithColor ? GatherDispatch.Colors : GatherDispatch.SourceTangents;
			Parameters.Adjacency = AdjacencyView;
			Parameters.DuplicatedVertices = DuplicatedVertices;
			Parameters.DuplicatedVertexRanges = DuplicatedVertexRanges;
			Parameters.NumVertices = GatherDispatch.NumVertices;
			Parameters.NumPoseBytes = GatherDispatch.NumPoseBytes;
			Parameters.bHasHighPrecisionTangents = GatherDispatch.bHasHighPrecisionTangents ? 1u : 0u;
			Parameters.FirstVertex = Section.FirstVertex;
			Parameters.NumSectionVertices = Section.NumVertices;
			Parameters.FirstTriangle = Section.FirstIndex / 3;
			Parameters.NumTriangles = Section.NumTriangles;
			Parameters.NumTexCoords = GatherDispatch.NumTexCoords;
			Parameters.ColorMaskChannel = bBlendsWithColor ? uint32(Section.ColorMaskChannel) : uint32(ESkinVertexColorChannel::None);
			Parameters.bMergesDuplicates = GatherDispatch.bIsMergingDuplicates ? 1u : 0u;

			// Sections with more vertices than one dispatch covers are gathered in vertex chunks.
			for (uint32 FirstLocalVertex = 0; FirstLocalVertex < Section.NumVertices; FirstLocalVertex += MaxVerticesPerDispatch)
			{
				const uint32 NumChunkVertices = FMath::Min(Section.NumVertices - FirstLocalVertex, MaxVerticesPerDispatch);
				const uint32 NumVertexGroups = FMath::DivideAndRoundUp(NumChunkVertices, FSkinningCacheGatherTangentsCS::ThreadGroupSize);
				Parameters.FirstLocalVertex = FirstLocalVertex;

				for (uint32 SlotWriteOffset = 0; SlotWriteOffset < GatherDispatch.NumSlotWrites; SlotWriteOffset += MaxSlotWritesPerDispatch)
				{
					const uint32 NumDispatchSlotWrites = FMath::Min(GatherDispatch.NumSlotWrites - SlotWriteOffset, MaxSlotWritesPerDispatch);
					Parameters.FirstSlotWrite = GatherDispatch.FirstSlotWrite + SlotWriteOffset;
					FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, FIntVector(NumVertexGroups, NumDispatchSlotWrites, 1));
				}
			}
		}
	});
}

FRDGBufferRef UE::SkinningCache::RecomputeTangents::AddBuildAdjacencyPasses(
	FRDGBuilder& GraphBuilder,
	FRHIShaderResourceView* Indices,
	uint32 NumVertices,
	uint32 NumTriangles)
{
	check(NumVertices > 0 && NumTriangles > 0);
	check(UE::HLSL::GetSkinningCacheNumAdjacencyWords(NumVertices, NumTriangles) <= UE::SkinningCache::GetMaxTypedViewElements());
	RDG_EVENT_SCOPE(GraphBuilder, "BuildAdjacency (%u vertices, %u triangles)", NumVertices, NumTriangles);

	FRDGBufferDesc AdjacencyDesc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), UE::HLSL::GetSkinningCacheNumAdjacencyWords(NumVertices, NumTriangles));
	AdjacencyDesc.Usage |= EBufferUsageFlags::SourceCopy;
	FRDGBufferRef Adjacency = GraphBuilder.CreateBuffer(AdjacencyDesc, TEXT("SkinningCache.RecomputeTangents.Adjacency"));
	FRDGBufferRef Cursors = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumVertices), TEXT("SkinningCache.RecomputeTangents.AdjacencyCursors"));
	FRDGBufferUAVRef AdjacencyUAV = GraphBuilder.CreateUAV(Adjacency, PF_R32_UINT);
	FRDGBufferUAVRef CursorsUAV = GraphBuilder.CreateUAV(Cursors, PF_R32_UINT);

	AddClearUAVPass(GraphBuilder, AdjacencyUAV, 0u);

	auto MakeParameters = [&]()
	{
		FSkinningCacheCountAdjacencyCS::FParameters* Parameters = GraphBuilder.AllocParameters<FSkinningCacheCountAdjacencyCS::FParameters>();
		Parameters->Indices = Indices;
		Parameters->Adjacency = AdjacencyUAV;
		Parameters->Cursors = CursorsUAV;
		Parameters->NumVertices = NumVertices;
		Parameters->NumTriangles = NumTriangles;
		return Parameters;
	};

	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const FIntVector TriangleGroups = FComputeShaderUtils::GetGroupCountWrapped(FMath::DivideAndRoundUp(NumTriangles, ThreadGroupSize));
	const FIntVector VertexGroups = FComputeShaderUtils::GetGroupCountWrapped(FMath::DivideAndRoundUp(NumVertices, ThreadGroupSize));

	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Count"), TShaderMapRef<FSkinningCacheCountAdjacencyCS>(ShaderMap), MakeParameters(), TriangleGroups);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Scan"), TShaderMapRef<FSkinningCacheScanAdjacencyCS>(ShaderMap), MakeParameters(), FIntVector(1, 1, 1));
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Fill"), TShaderMapRef<FSkinningCacheFillAdjacencyCS>(ShaderMap), MakeParameters(), TriangleGroups);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Sort"), TShaderMapRef<FSkinningCacheSortAdjacencyCS>(ShaderMap), MakeParameters(), VertexGroups);

	return Adjacency;
}
