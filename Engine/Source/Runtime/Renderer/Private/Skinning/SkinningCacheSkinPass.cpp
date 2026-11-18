// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheSkinPass.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "SystemTextures.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "RenderUtils.h"
#include "SkeletalRenderPublic.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"
#include "Skinning/SkinningCacheStorage.h"
#include "Skinning/SkinningTransformProvider.h"

class FSkinningCacheSkinCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningCacheSkinCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheSkinCS, FGlobalShader);

	static constexpr uint32 ThreadGroupSize = UE::SkinningCache::SkinThreadGroupSize;

	class FClothDim : SHADER_PERMUTATION_BOOL("SKINNING_CACHE_CLOTH");
	using FPermutationDomain = TShaderPermutationDomain<FClothDim>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_SRV(ByteAddressBuffer, SkinningHeaders)
		SHADER_PARAMETER_COMPRESSED_BONE_TRANSFORM_SRV(BoneTransforms)
		SHADER_PARAMETER_SRV(StructuredBuffer<uint>, SlotWrites)
		SHADER_PARAMETER_SRV(Buffer<float>, SourcePositions)
		SHADER_PARAMETER_SRV(Buffer<float4>, SourceTangents)
		SHADER_PARAMETER_SRV(Buffer<float>, MorphDeltas)
		SHADER_PARAMETER_SRV(Buffer<float2>, ClothPoses)
		SHADER_PARAMETER_SRV(StructuredBuffer<FClothSectionHeader>, ClothSections)
		SHADER_PARAMETER_SRV(Buffer<float4>, ClothMapping)
		SHADER_PARAMETER_SRV(Buffer<uint>, Weights)
		SHADER_PARAMETER_SRV(Buffer<uint>, WeightLookup)
		SHADER_PARAMETER_UAV(RWByteAddressBuffer, OutVertices)
		SHADER_PARAMETER_UAV(RWStructuredBuffer<int4>, OutDynamicMeshBounds)
		SHADER_PARAMETER(uint32, FirstSpanVertex)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER(uint32, BoneOffset)
		SHADER_PARAMETER(uint32, FirstSlotWrite)
		SHADER_PARAMETER(uint32, NumPoseBytes)
		SHADER_PARAMETER(uint32, WeightStride)
		SHADER_PARAMETER(uint32, MaxInfluences)
		SHADER_PARAMETER(uint32, WeightIndexSize)
		SHADER_PARAMETER(uint32, WeightSize)
		SHADER_PARAMETER(uint32, bVariableInfluences)
		SHADER_PARAMETER(uint32, bHasHighPrecisionTangents)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::SkinningCache::IsEnabled(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FSkinningCacheSkinCS, "/Engine/Private/Skinning/SkinningCache.usf", "SkinningCacheSkinCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FSkinningCacheSkinPassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, SkinningHeaders)
	SHADER_PARAMETER_RDG_COMPRESSED_BONE_TRANSFORM_SRV(SceneBoneTransforms)
	SHADER_PARAMETER_RDG_COMPRESSED_BONE_TRANSFORM_SRV(GatheredBoneTransforms)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SlotWrites)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, MorphDeltas)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float2>, ClothPoses)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FClothSectionHeader>, ClothSections)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutVertices)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<int4>, OutDynamicMeshBounds)
END_SHADER_PARAMETER_STRUCT()

bool UE::SkinningCache::FLODSource::Init(FRHICommandListBase& RHICmdList, const FSkeletalMeshLODRenderData& LODData, const FSkinWeightVertexBufferInfo& SkinWeights)
{
	FRHIShaderResourceView* WeightView = SkinWeights.InputWeightStreamSRV.GetReference();
	FRHIShaderResourceView* SourcePositions = LODData.StaticVertexBuffers.PositionVertexBuffer.GetSRV();
	FShaderResourceViewRHIRef SourceTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetOrCreateTangentsSRV(RHICmdList);
	const bool bVariable = (SkinWeights.BoneInfluenceType == GPUSkinBoneInfluenceType::UnlimitedBoneInfluence);
	FRHIShaderResourceView* Lookup = bVariable ? SkinWeights.InputWeightLookupStreamSRV.GetReference() : nullptr;

	if (!WeightView || !SourcePositions || !SourceTangents || (bVariable && !Lookup))
	{
		return false;
	}

	checkf(bVariable || (SkinWeights.MaxBoneInfluences % 4) == 0, TEXT("Constant influence skin weights store influences in groups of four (%u influences)."), SkinWeights.MaxBoneInfluences);

	Positions = SourcePositions;
	Tangents = SourceTangents;
	NumVertices = LODData.GetNumVertices();
	bHasHighPrecisionTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis();
	NumPoseBytes = UE::SkinningCache::GetNumPoseBytes(NumVertices, bHasHighPrecisionTangents);
	bHasVariableInfluences = bVariable;
	WeightStride = SkinWeights.InputWeightStride;
	MaxInfluences = SkinWeights.MaxBoneInfluences;
	WeightIndexSize = SkinWeights.InputWeightIndexSize & 0xFF;
	WeightSize = SkinWeights.InputWeightIndexSize >> 8;

	Weights = WeightView;
	WeightLookup = Lookup ? Lookup : WeightView;
	ClothMapping = LODData.ClothVertexBuffer.GetSRV();
	return true;
}

#if !UE_BUILD_SHIPPING
static int32 GSkinningCacheDebugMaxDispatchGroupsX = 0;
static FAutoConsoleVariableRef CVarSkinningCacheDebugMaxDispatchGroupsX(
	TEXT("r.Skinning.Cache.Debug.MaxDispatchGroupsX"),
	GSkinningCacheDebugMaxDispatchGroupsX,
	TEXT("When > 0, clamps the dispatch group count per dimension that skinning cache passes chunk against (testing). ")
	TEXT("Bone layouts are built when a source enters the cache, so set it before the meshes load."),
	ECVF_RenderThreadSafe);
#endif

uint32 UE::SkinningCache::GetMaxDispatchThreads(uint32 ThreadGroupSize)
{
	uint64 MaxGroups = uint64(GRHIMaxDispatchThreadGroupsPerDimension.X);

#if !UE_BUILD_SHIPPING
	if (GSkinningCacheDebugMaxDispatchGroupsX > 0)
	{
		MaxGroups = FMath::Min<uint64>(MaxGroups, uint64(GSkinningCacheDebugMaxDispatchGroupsX));
	}
#endif

	const uint64 MaxThreads = MaxGroups * ThreadGroupSize;
	return uint32(FMath::Min<uint64>(MaxThreads, MAX_uint32));
}

FRDGBufferRef UE::SkinningCache::AddSkinPass(
	FRDGBuilder& GraphBuilder,
	ERDGPassFlags PassFlags,
	const UE::SkinningCache::FSceneInputs& SceneInputs,
	const TArray<UE::SkinningCache::FSlotWriteDispatch, SceneRenderingAllocator>& SlotWriteDispatches,
	const TArray<UE::SkinningCache::FSkinSpan, SceneRenderingAllocator>& SkinSpans,
	const TArray<uint32, SceneRenderingAllocator>& SlotWrites,
	const TArray<UE::HLSL::FClothSectionHeader, SceneRenderingAllocator>& ClothSections,
	const TArray<FCompressedBoneTransform, SceneRenderingAllocator>& GatheredBoneTransforms,
	FRDGBufferRef DeformationInputs,
	FRDGBufferRef Output,
	FRDGBufferRef DynamicMeshBounds)
{
	FRDGBufferRef SlotWriteBuffer = UE::SkinningCache::CreateDeferredStructuredUploadBuffer(GraphBuilder, TEXT("SkinningCache.SlotWrites"), SlotWrites);
	FRDGBufferRef ClothSectionBuffer = UE::SkinningCache::CreateDeferredStructuredUploadBuffer(GraphBuilder, TEXT("SkinningCache.ClothSections"), ClothSections);
	FRDGBufferRef GatheredTransformBuffer = UE::SkinningCache::CreateDeferredUploadBuffer(GraphBuilder, GetCompressedBoneTransformBufferDesc(1), TEXT("SkinningCache.GatheredBoneTransforms"), GatheredBoneTransforms);

	FSkinningCacheSkinPassParameters* PassParameters = GraphBuilder.AllocParameters<FSkinningCacheSkinPassParameters>();
	PassParameters->SkinningHeaders = SceneInputs.Headers;
	PassParameters->SceneBoneTransforms = SceneInputs.BoneTransforms;
	PassParameters->SlotWrites = GraphBuilder.CreateSRV(SlotWriteBuffer);

	FRDGBufferRef DeformationInputBuffer = DeformationInputs ? DeformationInputs : GSystemTextures.GetDefaultBuffer(GraphBuilder, 2 * sizeof(float));
	PassParameters->MorphDeltas = GraphBuilder.CreateSRV(DeformationInputBuffer, PF_R32_FLOAT);
	PassParameters->ClothPoses = GraphBuilder.CreateSRV(DeformationInputBuffer, PF_G32R32F);
	PassParameters->ClothSections = GraphBuilder.CreateSRV(ClothSectionBuffer);
	PassParameters->GatheredBoneTransforms = GetCompressedBoneTransformSRV(GraphBuilder, GatheredTransformBuffer);
	PassParameters->OutVertices = GraphBuilder.CreateUAV(Output);
	PassParameters->OutDynamicMeshBounds = GraphBuilder.CreateUAV(DynamicMeshBounds);

	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const FSkinningCacheSkinCS::FPermutationDomain BonesAndMorphPermutation;
	FSkinningCacheSkinCS::FPermutationDomain ClothPermutation;
	ClothPermutation.Set<FSkinningCacheSkinCS::FClothDim>(true);

	const TShaderMapRef<FSkinningCacheSkinCS> BonesAndMorphShader(ShaderMap, BonesAndMorphPermutation);
	const TShaderMapRef<FSkinningCacheSkinCS> ClothShader(ShaderMap, ClothPermutation);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("Skinning"),
		PassParameters,
		PassFlags,
		[PassParameters, BonesAndMorphShader, ClothShader, &SlotWriteDispatches, &SkinSpans](FRHIComputeCommandList& RHICmdList)
	{
		if (SlotWriteDispatches.IsEmpty())
		{
			return;
		}

		FRHIShaderResourceView* SceneBoneTransforms = PassParameters->SceneBoneTransforms->GetRHI();
		FRHIShaderResourceView* GatheredBoneTransforms = PassParameters->GatheredBoneTransforms->GetRHI();

		FSkinningCacheSkinCS::FParameters Parameters;
		Parameters.SkinningHeaders = PassParameters->SkinningHeaders->GetRHI();
		Parameters.SlotWrites = PassParameters->SlotWrites->GetRHI();
		Parameters.MorphDeltas = PassParameters->MorphDeltas->GetRHI();
		Parameters.ClothPoses = PassParameters->ClothPoses->GetRHI();
		Parameters.ClothSections = PassParameters->ClothSections->GetRHI();
		Parameters.OutVertices = PassParameters->OutVertices->GetRHI();
		Parameters.OutDynamicMeshBounds = PassParameters->OutDynamicMeshBounds->GetRHI();

		for (const UE::SkinningCache::FSlotWriteDispatch& SlotWriteDispatch : SlotWriteDispatches)
		{
			const UE::SkinningCache::FLODSource& Source = SlotWriteDispatch.Source;
			const TShaderMapRef<FSkinningCacheSkinCS>& ComputeShader = Source.ClothMapping ? ClothShader : BonesAndMorphShader;

			Parameters.SourcePositions = Source.Positions;
			Parameters.SourceTangents = Source.Tangents;
			Parameters.Weights = Source.Weights;
			Parameters.WeightLookup = Source.WeightLookup;
			Parameters.ClothMapping = Source.ClothMapping;
			Parameters.NumPoseBytes = Source.NumPoseBytes;
			Parameters.bHasHighPrecisionTangents = Source.bHasHighPrecisionTangents ? 1 : 0;
			Parameters.WeightStride = Source.WeightStride;
			Parameters.MaxInfluences = Source.MaxInfluences;
			Parameters.WeightIndexSize = Source.WeightIndexSize;
			Parameters.WeightSize = Source.WeightSize;
			Parameters.bVariableInfluences = Source.bHasVariableInfluences ? 1u : 0u;
			const bool bReadsGatheredBoneTransforms = (SlotWriteDispatch.BoneTransformBuffer == UE::SkinningCache::EBoneTransformBuffer::Gathered);
			Parameters.BoneTransforms = bReadsGatheredBoneTransforms ? GatheredBoneTransforms : SceneBoneTransforms;

			const uint32 MaxSlotWritesPerDispatch = uint32(GRHIMaxDispatchThreadGroupsPerDimension.Y);

			for (const UE::SkinningCache::FSkinSpan& Span : MakeArrayView(SkinSpans).Mid(int32(SlotWriteDispatch.FirstSkinSpan), int32(SlotWriteDispatch.NumSkinSpans)))
			{
				Parameters.FirstSpanVertex = Span.FirstVertex;
				Parameters.NumVertices = Span.NumVertices;
				Parameters.BoneOffset = Span.BoneOffset;

				const uint32 NumVertexGroups = FMath::DivideAndRoundUp(Span.NumVertices, FSkinningCacheSkinCS::ThreadGroupSize);

				for (uint32 SlotWriteOffset = 0; SlotWriteOffset < SlotWriteDispatch.NumSlotWrites; SlotWriteOffset += MaxSlotWritesPerDispatch)
				{
					const uint32 NumDispatchSlotWrites = FMath::Min(SlotWriteDispatch.NumSlotWrites - SlotWriteOffset, MaxSlotWritesPerDispatch);
					Parameters.FirstSlotWrite = SlotWriteDispatch.FirstSlotWrite + SlotWriteOffset;
					FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, FIntVector(NumVertexGroups, NumDispatchSlotWrites, 1));
				}
			}
		}
	});

	return SlotWriteBuffer;
}
