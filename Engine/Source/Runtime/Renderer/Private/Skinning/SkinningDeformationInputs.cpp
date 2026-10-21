// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningDeformationInputs.h"
#include "Skinning/SkinningCacheTypes.h"

#include "Components/ExternalMorphSet.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "Rendering/MorphTargetVertexInfoBuffers.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"

DECLARE_GPU_STAT(SkinningDeformationInputs);

DECLARE_MEMORY_STAT(TEXT("Deformation Inputs: Used"), STAT_SkinningDeformationInputs_Used, STATGROUP_SkinningCache);
DECLARE_MEMORY_STAT(TEXT("Deformation Inputs: Committed"), STAT_SkinningDeformationInputs_Committed, STATGROUP_SkinningCache);

static int32 GSkinningDeformationInputsReservedMB = 256;
static FAutoConsoleVariableRef CVarSkinningDeformationInputsReservedMB(
	TEXT("r.Skinning.DeformationInputs.ReservedMB"),
	GSkinningDeformationInputsReservedMB,
	TEXT("Address space the morph delta and cloth pose storage reserves where reserved resources are supported (read once)."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);

namespace UE::DeformationInputs
{
	static constexpr uint32 ThreadGroupSize = SKINNING_CACHE_THREAD_GROUP_SIZE;
	static constexpr uint32 NumMorphDeltaFloats = SKINNING_CACHE_NUM_MORPH_DELTA_FLOATS;
	static constexpr uint32 NumClothPoseFloats = SKINNING_CACHE_NUM_CLOTH_POSE_FLOATS;

	template<typename RangeType>
	static bool HasContent(const RangeType& Range)
	{
		return Range.Block.IsValid() && Range.History.bHasContent;
	}

	template<typename RangeType>
	static uint32 GetCurrentByteOffset(const RangeType& Range)
	{
		return Range.Block.Offset + Range.History.CurrentHalf * Range.NumHalfBytes;
	}

	template<typename RangeType>
	static uint32 GetPreviousByteOffset(const RangeType& Range)
	{
		const bool bWasWrittenLastUpdate = Range.History.UpdatedFrameNumber == Range.History.LastUpdateFrameNumber;
		const bool bHasPreviousContent = Range.History.bHasPrevious && bWasWrittenLastUpdate;
		const uint32 PreviousHalf = bHasPreviousContent ? (Range.History.CurrentHalf ^ 1) : Range.History.CurrentHalf;
		return Range.Block.Offset + PreviousHalf * Range.NumHalfBytes;
	}

	static void AppendGroups(TArray<uint32, SceneRenderingAllocator>& Groups, uint32 HeaderIndex, uint32 NumGroups)
	{
		const int32 FirstGroup = Groups.AddUninitialized(NumGroups);
		for (uint32& Group : MakeArrayView(Groups.GetData() + FirstGroup, NumGroups))
		{
			Group = HeaderIndex;
		}
	}

	struct FMorphAccumulateDispatch
	{
		FRHIShaderResourceView* MorphData = nullptr;
		FVector2f Precision = FVector2f::ZeroVector;
		uint32 FirstGroup = 0;
		uint32 NumGroups = 0;
	};

	/** One graph's gathered work, from the gather task to the passes. */
	struct FFrameWork
	{
		TArray<UE::HLSL::FMorphRangeHeader, SceneRenderingAllocator> MorphRanges;
		TArray<uint32, SceneRenderingAllocator> MorphRangeGroups;
		TArray<UE::HLSL::FMorphAccumulateHeader, SceneRenderingAllocator> MorphAccumulates;
		TArray<uint32, SceneRenderingAllocator> MorphAccumulateGroups;
		TArray<FMorphAccumulateDispatch, SceneRenderingAllocator> MorphAccumulateDispatches;
		TArray<float, SceneRenderingAllocator> ClothUploads;
		TArray<UE::HLSL::FClothScatterHeader, SceneRenderingAllocator> ClothScatters;
		TArray<uint32, SceneRenderingAllocator> ClothScatterGroups;
		UE::Tasks::FTask GatherTask;
	};

	FMorphScale ComputeMorphScale(TConstArrayView<FMorphContribution> Contributions)
	{
		FVector4 MinAccumulated(0, 0, 0, 0);
		FVector4 MaxAccumulated(0, 0, 0, 0);
		FVector4 MaxMagnitude(0, 0, 0, 0);

		for (const FMorphContribution& Contribution : Contributions)
		{
			const FMorphTargetVertexInfoBuffers& MorphBuffers = *Contribution.MorphBuffers;

			for (uint32 MorphIndex = 0; MorphIndex < MorphBuffers.GetNumMorphs(); ++MorphIndex)
			{
				const FVector4f& MinMorph = MorphBuffers.GetMinimumMorphScale(MorphIndex);
				const FVector4f& MaxMorph = MorphBuffers.GetMaximumMorphScale(MorphIndex);
				const double Weight = Contribution.Weights.IsValidIndex(int32(MorphIndex)) ? Contribution.Weights[MorphIndex] : 0.0;
				const bool bIsNegativeWeight = Weight < 0.0;

				for (int32 Component = 0; Component < 4; ++Component)
				{
					const double MorphMin = FMath::Min<double>(MinMorph[Component], 0.0);
					const double MorphMax = FMath::Max<double>(MaxMorph[Component], 0.0);
					const double WeightedMin = Weight * (bIsNegativeWeight ? MorphMax : MorphMin);
					const double WeightedMax = Weight * (bIsNegativeWeight ? MorphMin : MorphMax);
					MinAccumulated[Component] += WeightedMin;
					MaxAccumulated[Component] += WeightedMax;

					const double MorphMagnitude = FMath::Max<double>(FMath::Abs(MinMorph[Component]), FMath::Abs(MaxMorph[Component]));
					const double AccumulatedMagnitude = FMath::Max<double>(FMath::Abs(MinAccumulated[Component]), FMath::Abs(MaxAccumulated[Component]));
					MaxMagnitude[Component] = FMath::Max(MaxMagnitude[Component], FMath::Max(MorphMagnitude, AccumulatedMagnitude));
				}
			}
		}

		constexpr double ScaleToInt24 = 16777216.0;

		FMorphScale Result;
		for (int32 Component = 0; Component < 4; ++Component)
		{
			const double Magnitude = FMath::Max<double>(MaxMagnitude[Component], 1.0);
			Result.Scale[Component] = float(ScaleToInt24 / Magnitude);
			Result.InvScale[Component] = float(Magnitude / ScaleToInt24);
		}

		return Result;
	}

	void AdvanceRangeHistory(FRangeHistory& History, uint32 FrameNumber, bool bWritesContent)
	{
		if (bWritesContent)
		{
			const bool bIsConsecutive = History.bHasContent && (FrameNumber == History.LastUpdateFrameNumber + 1);
			if (bIsConsecutive)
			{
				History.CurrentHalf ^= 1;
			}

			History.bHasPrevious = bIsConsecutive;
			History.bHasContent = true;
			History.UpdatedFrameNumber = FrameNumber;
		}

		History.LastUpdateFrameNumber = FrameNumber;
	}
}

struct FDeformationInputsUpdate
{
	UE::DeformationInputs::FFrameWork* Work = nullptr;
};

RDG_REGISTER_BLACKBOARD_STRUCT(FDeformationInputsUpdate)

class FClearMorphDeltasCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FClearMorphDeltasCS);
	SHADER_USE_PARAMETER_STRUCT(FClearMorphDeltasCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, MorphDeltas)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FMorphRangeHeader>, Ranges)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RangeGroups)
		SHADER_PARAMETER(uint32, NumRangeGroups)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), UE::DeformationInputs::ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FClearMorphDeltasCS, "/Engine/Private/Skinning/SkinningMorphDeltas.usf", "ClearMorphDeltasCS", SF_Compute);

class FNormalizeMorphDeltasCS : public FClearMorphDeltasCS
{
public:
	DECLARE_GLOBAL_SHADER(FNormalizeMorphDeltasCS);
	SHADER_USE_PARAMETER_STRUCT(FNormalizeMorphDeltasCS, FClearMorphDeltasCS);
};

IMPLEMENT_GLOBAL_SHADER(FNormalizeMorphDeltasCS, "/Engine/Private/Skinning/SkinningMorphDeltas.usf", "NormalizeMorphDeltasCS", SF_Compute);

class FAccumulateMorphDeltasCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FAccumulateMorphDeltasCS);
	SHADER_USE_PARAMETER_STRUCT(FAccumulateMorphDeltasCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_UAV(RWBuffer<uint>, MorphDeltas)
		SHADER_PARAMETER_SRV(StructuredBuffer<FMorphRangeHeader>, Ranges)
		SHADER_PARAMETER_SRV(StructuredBuffer<FMorphAccumulateHeader>, Accumulates)
		SHADER_PARAMETER_SRV(Buffer<uint>, AccumulateGroups)
		SHADER_PARAMETER_SRV(ByteAddressBuffer, MorphData)
		SHADER_PARAMETER(FVector2f, Precision)
		SHADER_PARAMETER(uint32, FirstAccumulateGroup)
		SHADER_PARAMETER(uint32, NumAccumulateGroups)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return FClearMorphDeltasCS::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FClearMorphDeltasCS::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FAccumulateMorphDeltasCS, "/Engine/Private/Skinning/SkinningMorphDeltas.usf", "AccumulateMorphDeltasCS", SF_Compute);

class FScatterClothPosesCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FScatterClothPosesCS);
	SHADER_USE_PARAMETER_STRUCT(FScatterClothPosesCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, ClothPoses)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, Uploads)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FClothScatterHeader>, Scatters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, ScatterGroups)
		SHADER_PARAMETER(uint32, NumScatterGroups)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return FClearMorphDeltasCS::ShouldCompilePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FClearMorphDeltasCS::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FScatterClothPosesCS, "/Engine/Private/Skinning/SkinningClothPoses.usf", "ScatterClothPosesCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FAccumulateMorphDeltasPassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, MorphDeltas)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FMorphRangeHeader>, Ranges)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FMorphAccumulateHeader>, Accumulates)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, AccumulateGroups)
END_SHADER_PARAMETER_STRUCT()

FSkinningDeformationInputs::FSkinningDeformationInputs()
	: Storage(uint64(FMath::Max(GSkinningDeformationInputsReservedMB, 1)) << 20, TEXT("Skinning.DeformationInputs"))
{
}

FSkinningDeformationInputs::~FSkinningDeformationInputs()
{
	DEC_MEMORY_STAT_BY(STAT_SkinningDeformationInputs_Used, ReportedUsedBytes);
	DEC_MEMORY_STAT_BY(STAT_SkinningDeformationInputs_Committed, ReportedCommittedBytes);
}

bool FSkinningDeformationInputs::IsEnabled()
{
	static const IConsoleVariable* CVarDeformationInputs = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Skinning.Cache.DeformationInputs"));
	return CVarDeformationInputs && CVarDeformationInputs->GetInt() != 0;
}

void FSkinningDeformationInputs::ReleaseRange(FMorphDeltaRange& Range)
{
	Releases.AddBlock(Storage, Range.Block);
	Range = FMorphDeltaRange();
}

void FSkinningDeformationInputs::ReleasePrimitive(TUniquePtr<FPrimitive>& Primitive)
{
	ReleaseRange(Primitive->RasterMorphDeltas);
	ReleaseRange(Primitive->RayTracingMorphDeltas);

	for (const FClothPoseRange& Pose : Primitive->ClothPoses)
	{
		Releases.AddBlock(Storage, Pose.Block);
	}

	Primitive.Reset();
}

void FSkinningDeformationInputs::RemovePrimitive(int32 PrimitiveIndex)
{
	if (!Primitives.IsValidIndex(PrimitiveIndex) || !Primitives[PrimitiveIndex])
	{
		return;
	}

	ReleasePrimitive(Primitives[PrimitiveIndex]);
}

UE::Tasks::FTask FSkinningDeformationInputs::GetGatherTask(FRDGBuilder& GraphBuilder)
{
	const FDeformationInputsUpdate* Update = GraphBuilder.Blackboard.Get<FDeformationInputsUpdate>();
	return Update ? Update->Work->GatherTask : UE::Tasks::FTask();
}

void FSkinningDeformationInputs::LaunchGather(FRDGBuilder& GraphBuilder, const UE::DeformationInputs::FMeshObjectUpdates& Updates, const UE::Tasks::FTask& Prerequisite)
{
	check(!GraphBuilder.Blackboard.Get<FDeformationInputsUpdate>());

	UE::DeformationInputs::FFrameWork& Work = *GraphBuilder.AllocObject<UE::DeformationInputs::FFrameWork>();
	GraphBuilder.Blackboard.Create<FDeformationInputsUpdate>(FDeformationInputsUpdate{ .Work = &Work });

	Work.GatherTask = GraphBuilder.AddCommandListSetupTask([this, &Updates, &Work](FRHICommandList& RHICmdList)
	{
		Gather(RHICmdList, Updates, Work);

	}, MakeArrayView({ Prerequisite }));
}

void FSkinningDeformationInputs::Gather(FRHICommandListBase& RHICmdList, const UE::DeformationInputs::FMeshObjectUpdates& Updates, UE::DeformationInputs::FFrameWork& Work)
{
	using namespace UE::DeformationInputs;

	TRACE_CPUPROFILER_EVENT_SCOPE(Skinning::GatherDeformationInputs);

	Releases.ReleaseBlocks();

	struct FAccumulateBucket
	{
		TArray<UE::HLSL::FMorphAccumulateHeader, SceneRenderingAllocator> Accumulates;
		const FMorphTargetVertexInfoBuffers* MorphBuffers = nullptr;
		uint32 NumGroups = 0;
	};

	TArray<FAccumulateBucket, SceneRenderingAllocator> AccumulateBuckets;
	FSkeletalMeshObject::FDeformationInputs Inputs;

	Work.MorphRanges.Reserve(2 * Updates.Num());

	const auto AddAccumulation = [&Work, &AccumulateBuckets](const FMorphDeltaRange& Range, TConstArrayView<FMorphContribution> Contributions)
	{
		const FMorphScale MorphScale = ComputeMorphScale(Contributions);
		const uint32 Offset = GetCurrentByteOffset(Range) / sizeof(float);
		const uint32 RangeIndex = uint32(Work.MorphRanges.Num());

		Work.MorphRanges.Add(
		{
			  .Offset = Offset
			, .NumVertices = Range.NumVertices
			, .FirstGroup = uint32(Work.MorphRangeGroups.Num())
			, .Scale = MorphScale.Scale
			, .InvScale = MorphScale.InvScale
		});

		AppendGroups(Work.MorphRangeGroups, RangeIndex, FMath::DivideAndRoundUp(Range.NumVertices, ThreadGroupSize));

		for (const FMorphContribution& Contribution : Contributions)
		{
			const FMorphTargetVertexInfoBuffers& MorphBuffers = *Contribution.MorphBuffers;

			if (!Contribution.bIsActive || !MorphBuffers.IsRHIInitialized() || !MorphBuffers.MorphDataSRV)
			{
				continue;
			}

			FAccumulateBucket* Bucket = AccumulateBuckets.FindByPredicate([&MorphBuffers](const FAccumulateBucket& Candidate)
			{
				return Candidate.MorphBuffers == &MorphBuffers;
			});

			if (!Bucket)
			{
				Bucket = &AccumulateBuckets.Add_GetRef({ .MorphBuffers = &MorphBuffers });
			}

			const uint32 NumWeightedMorphs = FMath::Min(uint32(Contribution.Weights.Num()), MorphBuffers.GetNumMorphs());

			for (uint32 MorphIndex = 0; MorphIndex < NumWeightedMorphs; ++MorphIndex)
			{
				const float Weight = Contribution.Weights[MorphIndex];
				const uint32 NumBatches = MorphBuffers.GetNumBatches(MorphIndex);

				if (Weight == 0.0f || NumBatches == 0)
				{
					continue;
				}

				Bucket->Accumulates.Add(
				{
					  .RangeIndex = RangeIndex
					, .BatchStart = MorphBuffers.GetBatchStartOffset(MorphIndex)
					, .FirstGroup = Bucket->NumGroups
					, .Weight = Weight
				});

				Bucket->NumGroups += NumBatches;
			}
		}
	};

	// Ranges cover one LOD; a LOD change allocates a new range without history.
	const auto AllocateRange = [this, &RHICmdList](FMorphDeltaRange& Range, int32 LODIndex, uint32 NumVertices, uint32 NumHalves)
	{
		const bool bHasRange = Range.Block.IsValid() && Range.LODIndex == LODIndex;
		if (bHasRange)
		{
			return false;
		}

		ReleaseRange(Range);

		const uint64 NumHalfBytes = Align(uint64(NumVertices) * NumMorphDeltaFloats * sizeof(float), uint64(UE::SkinningCache::FStorage::Alignment));
		const uint64 NumBytes = NumHalfBytes * NumHalves;
		if (NumBytes > MAX_uint32)
		{
			return false;
		}

		Range.Block = Storage.AllocateBlock(RHICmdList, uint32(NumBytes));
		Range.NumHalfBytes = NumHalfBytes;
		Range.NumVertices = NumVertices;
		Range.LODIndex = LODIndex;
		return true;
	};

	for (const FMeshObjectUpdate& Update : Updates)
	{
		Update.MeshObject->GetDeformationInputs(Inputs);

		const FSkeletalMeshRenderData& RenderData = Update.MeshObject->GetSkeletalMeshRenderData();
		if (!RenderData.LODRenderData.IsValidIndex(Inputs.LODIndex))
		{
			continue;
		}

		int32 RayTracingLODIndex = Inputs.LODIndex;
#if RHI_RAYTRACING
		RayTracingLODIndex = Update.MeshObject->GetRayTracingLOD();
#endif
		const bool bHasRayTracingLOD = RayTracingLODIndex != Inputs.LODIndex && RenderData.LODRenderData.IsValidIndex(RayTracingLODIndex);

		const FSkeletalMeshLODRenderData& LODData = RenderData.LODRenderData[Inputs.LODIndex];
		const FMorphTargetVertexInfoBuffers& LODMorphBuffers = LODData.MorphTargetVertexInfoBuffers;
		const bool bHasLODMorphs = LODMorphBuffers.IsRHIInitialized() && LODMorphBuffers.GetNumMorphs() > 0;
		const bool bHasRasterMorphs = bHasLODMorphs || !Inputs.ExternalMorphs.IsEmpty();

		const FMorphTargetVertexInfoBuffers* RayTracingMorphBuffers = bHasRayTracingLOD ? &RenderData.LODRenderData[RayTracingLODIndex].MorphTargetVertexInfoBuffers : nullptr;
		const bool bHasRayTracingMorphs = RayTracingMorphBuffers && RayTracingMorphBuffers->IsRHIInitialized() && RayTracingMorphBuffers->GetNumMorphs() > 0;

		const bool bHasMorphs = bHasRasterMorphs || bHasRayTracingMorphs;
		const bool bHasCloth = Inputs.ClothSimulData != nullptr;
		const bool bHasInputs = bHasMorphs || bHasCloth;

		Primitives.SetNum(FMath::Max(Primitives.Num(), Update.PrimitiveIndex + 1));
		TUniquePtr<FPrimitive>& PrimitivePtr = Primitives[Update.PrimitiveIndex];

		const bool bReplacesPrimitive = PrimitivePtr && (!bHasInputs || PrimitivePtr->RenderData != &RenderData);
		if (bReplacesPrimitive)
		{
			ReleasePrimitive(PrimitivePtr);
		}

		if (!bHasInputs)
		{
			continue;
		}

		if (!PrimitivePtr)
		{
			PrimitivePtr = MakeUnique<FPrimitive>();
			PrimitivePtr->RenderData = &RenderData;
		}

		FPrimitive& Primitive = *PrimitivePtr;

		if (!bHasRasterMorphs)
		{
			ReleaseRange(Primitive.RasterMorphDeltas);
		}

		if (!bHasRayTracingMorphs)
		{
			ReleaseRange(Primitive.RayTracingMorphDeltas);
		}

		if (bHasMorphs && (Inputs.bHasChangedMorphTargets || Primitive.MorphTargetWeights.IsEmpty()))
		{
			Primitive.MorphTargetWeights = TArray<float>(Inputs.MorphTargetWeights.GetData(), Inputs.MorphTargetWeights.Num());
			Primitive.ExternalMorphs.Reset();

			for (const FSkeletalMeshObject::FDeformationInputs::FExternalMorphs& External : Inputs.ExternalMorphs)
			{
				Primitive.ExternalMorphs.Add(
				{
					  .MorphSet = External.MorphSet
					, .Weights = TArray<float>(External.Weights.GetData(), External.Weights.Num())
					, .bIsActive = External.bIsActive
				});
			}
		}

		// Raster LOD morphs: asset and external morphs, current and previous halves.
		if (bHasRasterMorphs)
		{
			FMorphDeltaRange& Range = Primitive.RasterMorphDeltas;
			const uint32 NumVertices = LODData.GetNumVertices();
			const uint32 NumHalves = 2;
			const bool bIsNewRange = AllocateRange(Range, Inputs.LODIndex, NumVertices, NumHalves);

			if (Range.Block.IsValid())
			{
				const bool bWritesContent = bIsNewRange || Inputs.bHasChangedMorphTargets;
				AdvanceRangeHistory(Range.History, Inputs.FrameNumber, bWritesContent);

				if (bWritesContent)
				{
					TArray<FMorphContribution, TInlineAllocator<4>> Contributions;
					Contributions.Add({ .MorphBuffers = &LODMorphBuffers, .Weights = Primitive.MorphTargetWeights });

					for (const FExternalMorphs& External : Primitive.ExternalMorphs)
					{
						Contributions.Add({ .MorphBuffers = &External.MorphSet->MorphBuffers, .Weights = External.Weights, .bIsActive = External.bIsActive });
					}

					AddAccumulation(Range, Contributions);
				}
			}
		}

		// Ray tracing LOD morphs with a bias: asset morphs only (external sets belong to the raster LOD), current half only.
		if (bHasRayTracingMorphs)
		{
			FMorphDeltaRange& Range = Primitive.RayTracingMorphDeltas;
			const uint32 NumVertices = RenderData.LODRenderData[RayTracingLODIndex].GetNumVertices();
			const uint32 NumHalves = 1;
			const bool bIsNewRange = AllocateRange(Range, RayTracingLODIndex, NumVertices, NumHalves);
			const bool bWritesContent = bIsNewRange || Inputs.bHasChangedMorphTargets;

			if (Range.Block.IsValid() && bWritesContent)
			{
				Range.History.bHasContent = true;

				const FMorphContribution Contributions[] = { { .MorphBuffers = RayTracingMorphBuffers, .Weights = Primitive.MorphTargetWeights } };
				AddAccumulation(Range, Contributions);
			}
		}

		// Cloth: one pose range per simulated cloth asset (sections and LODs share it), uploaded on every update that simulated.
		{
			Primitive.SectionClothPoses.Init(INDEX_NONE, LODData.RenderSections.Num());
			Primitive.ClothWorldScale = Inputs.ClothWorldScale;
			Primitive.ClothBlendWeight = Inputs.ClothBlendWeight;

			TBitArray<SceneRenderingBitArrayAllocator> UsedPoses(false, Primitive.ClothPoses.Num());

			TArray<int32, TInlineAllocator<2>> ClothLODIndices = { Inputs.LODIndex };
			if (bHasRayTracingLOD)
			{
				ClothLODIndices.Add(RayTracingLODIndex);
			}

			for (const int32 ClothLODIndex : ClothLODIndices)
			{
				const bool bIsRasterLOD = ClothLODIndex == Inputs.LODIndex;
				const TArray<FSkelMeshRenderSection>& ClothSections = RenderData.LODRenderData[ClothLODIndex].RenderSections;

				for (int32 SectionIndex = 0; bHasCloth && SectionIndex < ClothSections.Num(); ++SectionIndex)
				{
					const FSkelMeshRenderSection& Section = ClothSections[SectionIndex];
					const FClothSimulData* SimulData = Section.HasClothingData() ? Inputs.ClothSimulData->Find(Section.CorrespondClothAssetIndex) : nullptr;
					const int32 ClothLODBias = SimulData ? ClothLODIndex - SimulData->LODIndex : INDEX_NONE;
					const bool bHasMapping = SimulData
						&& SimulData->LODIndex != INDEX_NONE
						&& ClothLODBias >= 0
						&& Section.ClothMappingDataLODs.IsValidIndex(ClothLODBias)
						&& !Section.ClothMappingDataLODs[ClothLODBias].IsEmpty()
						&& !SimulData->Positions.IsEmpty()
						&& SimulData->Positions.Num() == SimulData->Normals.Num();
					if (!bHasMapping)
					{
						continue;
					}

					int32 PoseIndex = Primitive.ClothPoses.IndexOfByPredicate([&Section](const FClothPoseRange& Pose)
					{
						return Pose.ClothAssetIndex == Section.CorrespondClothAssetIndex;
					});
					if (PoseIndex != INDEX_NONE && UsedPoses[PoseIndex])
					{
						if (bIsRasterLOD)
						{
							Primitive.SectionClothPoses[SectionIndex] = PoseIndex;
						}
						continue;
					}

					if (PoseIndex == INDEX_NONE)
					{
						PoseIndex = Primitive.ClothPoses.Add({ .ClothAssetIndex = Section.CorrespondClothAssetIndex });
						UsedPoses.Add(false);
					}

					FClothPoseRange& Pose = Primitive.ClothPoses[PoseIndex];
					const uint32 NumSimulatedVertices = uint32(SimulData->Positions.Num());

					if (!Pose.Block.IsValid() || Pose.NumSimulatedVertices != NumSimulatedVertices)
					{
						Releases.AddBlock(Storage, Pose.Block);
						Pose.NumHalfBytes = Align(NumSimulatedVertices * NumClothPoseFloats * sizeof(float), UE::SkinningCache::FStorage::Alignment);
						Pose.NumSimulatedVertices = NumSimulatedVertices;
						Pose.Block = Storage.AllocateBlock(RHICmdList, 2 * Pose.NumHalfBytes);
						Pose.History = FRangeHistory();
					}

					if (!Pose.Block.IsValid())
					{
						continue;
					}

					const bool bWritesContent = true;
					AdvanceRangeHistory(Pose.History, Inputs.FrameNumber, bWritesContent);

					const FMatrix44f ClothToLocal = FMatrix44f(SimulData->ComponentRelativeTransform.ToMatrixWithScale());
					Pose.PreviousClothToLocal = Pose.History.bHasPrevious ? Pose.ClothToLocal : ClothToLocal;
					Pose.ClothToLocal = ClothToLocal;
					Pose.SimulationLODIndex = SimulData->LODIndex;

					const uint32 SourceOffset = uint32(Work.ClothUploads.Num());
					const uint32 NumFloats = NumSimulatedVertices * NumClothPoseFloats;
					Work.ClothUploads.AddUninitialized(NumFloats);
					float* Destination = &Work.ClothUploads[SourceOffset];

					for (uint32 VertexIndex = 0; VertexIndex < NumSimulatedVertices; ++VertexIndex)
					{
						const FVector3f& Position = SimulData->Positions[VertexIndex];
						const FVector3f& Normal = SimulData->Normals[VertexIndex];
						Destination[0] = Position.X;
						Destination[1] = Position.Y;
						Destination[2] = Position.Z;
						Destination[3] = Normal.X;
						Destination[4] = Normal.Y;
						Destination[5] = Normal.Z;
						Destination += NumClothPoseFloats;
					}

					const uint32 ScatterIndex = uint32(Work.ClothScatters.Num());

					Work.ClothScatters.Add(
					{
						  .DestinationOffset = GetCurrentByteOffset(Pose) / sizeof(float)
						, .SourceOffset = SourceOffset
						, .NumFloats = NumFloats
						, .FirstGroup = uint32(Work.ClothScatterGroups.Num())
					});

					AppendGroups(Work.ClothScatterGroups, ScatterIndex, FMath::DivideAndRoundUp(NumFloats, ThreadGroupSize));

					UsedPoses[PoseIndex] = true;

					if (bIsRasterLOD)
					{
						Primitive.SectionClothPoses[SectionIndex] = PoseIndex;
					}
				}
			}

			// Poses of assets that did not simulate this update are released; their sections skin without cloth.
			for (int32 PoseIndex = Primitive.ClothPoses.Num() - 1; PoseIndex >= 0; --PoseIndex)
			{
				if (UsedPoses[PoseIndex])
				{
					continue;
				}

				Releases.AddBlock(Storage, Primitive.ClothPoses[PoseIndex].Block);
				Primitive.ClothPoses.RemoveAt(PoseIndex);

				for (int32& SectionPose : Primitive.SectionClothPoses)
				{
					SectionPose = (SectionPose > PoseIndex) ? SectionPose - 1 : SectionPose;
				}
			}
		}
	}

	// Stats
	{
		const uint64 UsedBytes = Storage.GetUsedBytes();

		DEC_MEMORY_STAT_BY(STAT_SkinningDeformationInputs_Used, ReportedUsedBytes);
		INC_MEMORY_STAT_BY(STAT_SkinningDeformationInputs_Used, UsedBytes);
		ReportedUsedBytes = UsedBytes;

		CSV_CUSTOM_STAT(SkinningRasterCache, DeformationInputsUsedMB, float(double(UsedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	}

	// One accumulate dispatch per morph data buffer, across every range it contributes to.
	{
		uint32 NumAccumulateGroups = 0;
		for (const FAccumulateBucket& Bucket : AccumulateBuckets)
		{
			NumAccumulateGroups += Bucket.NumGroups;
		}

		Work.MorphAccumulateGroups.Reserve(NumAccumulateGroups);

		for (FAccumulateBucket& Bucket : AccumulateBuckets)
		{
			if (Bucket.Accumulates.IsEmpty())
			{
				continue;
			}

			Work.MorphAccumulateDispatches.Add(
			{
				  .MorphData = Bucket.MorphBuffers->MorphDataSRV
				, .Precision = FVector2f(Bucket.MorphBuffers->GetPositionPrecision(), Bucket.MorphBuffers->GetTangentZPrecision())
				, .FirstGroup = uint32(Work.MorphAccumulateGroups.Num())
				, .NumGroups = Bucket.NumGroups
			});

			const uint32 FirstAccumulate = uint32(Work.MorphAccumulates.Num());
			const int32 NumBucketAccumulates = Bucket.Accumulates.Num();
			for (int32 Index = 0; Index < NumBucketAccumulates; ++Index)
			{
				const uint32 EndGroup = Index + 1 < NumBucketAccumulates ? Bucket.Accumulates[Index + 1].FirstGroup : Bucket.NumGroups;
				AppendGroups(Work.MorphAccumulateGroups, FirstAccumulate + Index, EndGroup - Bucket.Accumulates[Index].FirstGroup);
			}

			if (Work.MorphAccumulates.IsEmpty())
			{
				Work.MorphAccumulates = MoveTemp(Bucket.Accumulates);
			}
			else
			{
				Work.MorphAccumulates.Append(Bucket.Accumulates);
			}
		}
	}
}

FGPUSkinSceneDeformationInputs FSkinningDeformationInputs::GetVertexFactoryInputs(int32 PrimitiveIndex, TArray<FGPUSkinSceneClothPose>& OutClothPoses) const
{
	using namespace UE::DeformationInputs;

	OutClothPoses.Reset();

	const FPrimitive* Primitive = Primitives.IsValidIndex(PrimitiveIndex) ? Primitives[PrimitiveIndex].Get() : nullptr;
	if (Primitive && ClothPoseView)
	{
		OutClothPoses.SetNum(Primitive->SectionClothPoses.Num());

		for (int32 SectionIndex = 0; SectionIndex < Primitive->SectionClothPoses.Num(); ++SectionIndex)
		{
			const int32 PoseIndex = Primitive->SectionClothPoses[SectionIndex];
			if (PoseIndex == INDEX_NONE)
			{
				continue;
			}

			const FClothPoseRange& Pose = Primitive->ClothPoses[PoseIndex];
			constexpr uint32 BytesPerFloat2 = 2 * sizeof(float);

			OutClothPoses[SectionIndex] =
			{
				  .View = ClothPoseView
				, .ClothToLocal = Pose.ClothToLocal
				, .PreviousClothToLocal = Pose.PreviousClothToLocal
				, .WorldScale = Primitive->ClothWorldScale
				, .BlendWeight = Primitive->ClothBlendWeight
				, .CurrentOffset = GetCurrentByteOffset(Pose) / BytesPerFloat2
				, .PreviousOffset = GetPreviousByteOffset(Pose) / BytesPerFloat2
			};
		}
	}

	return { .MorphDeltas = GetMorphDeltas(PrimitiveIndex), .ClothPoses = OutClothPoses };
}

FGPUSkinSceneMorphDeltas FSkinningDeformationInputs::GetMorphDeltas(int32 PrimitiveIndex) const
{
	using namespace UE::DeformationInputs;

	const FPrimitive* Primitive = Primitives.IsValidIndex(PrimitiveIndex) ? Primitives[PrimitiveIndex].Get() : nullptr;
	if (!MorphDeltaView || !Primitive || !HasContent(Primitive->RasterMorphDeltas))
	{
		return {};
	}

	const FMorphDeltaRange& Range = Primitive->RasterMorphDeltas;

	return
	{
		  .View = MorphDeltaView
		, .CurrentOffset = GetCurrentByteOffset(Range) / sizeof(float)
		, .PreviousOffset = GetPreviousByteOffset(Range) / sizeof(float)
		, .UpdatedFrameNumber = Range.History.UpdatedFrameNumber
	};
}

UE::DeformationInputs::FMorphDeltaOffsets FSkinningDeformationInputs::FindMorphDeltaOffsets(int32 PrimitiveIndex, int32 LODIndex) const
{
	using namespace UE::DeformationInputs;

	const FPrimitive* Primitive = Primitives.IsValidIndex(PrimitiveIndex) ? Primitives[PrimitiveIndex].Get() : nullptr;
	if (!MorphDeltaView || !Primitive)
	{
		return {};
	}

	for (const FMorphDeltaRange* Range : { &Primitive->RasterMorphDeltas, &Primitive->RayTracingMorphDeltas })
	{
		if (HasContent(*Range) && Range->LODIndex == LODIndex)
		{
			return
			{
				  .Current = GetCurrentByteOffset(*Range) / uint32(sizeof(float))
				, .Previous = GetPreviousByteOffset(*Range) / uint32(sizeof(float))
			};
		}
	}

	return {};
}

uint32 FSkinningDeformationInputs::AppendClothSections(int32 PrimitiveIndex, int32 LODIndex, TArray<UE::HLSL::FClothSectionHeader>& OutSections) const
{
	using namespace UE::DeformationInputs;

	const FPrimitive* Primitive = Primitives.IsValidIndex(PrimitiveIndex) ? Primitives[PrimitiveIndex].Get() : nullptr;
	if (!Primitive || !ClothPoseView || !Primitive->RenderData->LODRenderData.IsValidIndex(LODIndex))
	{
		return 0;
	}

	const FSkeletalMeshLODRenderData& LODData = Primitive->RenderData->LODRenderData[LODIndex];
	const TArray<FClothBufferIndexMapping>& ClothIndexMappings = LODData.ClothVertexBuffer.GetClothIndexMapping();
	const uint32 FirstSection = uint32(OutSections.Num());

	for (const FSkelMeshRenderSection& Section : LODData.RenderSections)
	{
		if (!Section.HasClothingData() || Section.ClothMappingDataLODs.IsEmpty() || Section.NumVertices == 0)
		{
			continue;
		}

		UE::HLSL::FClothSectionHeader& Header = OutSections.AddZeroed_GetRef();
		Header.FirstVertex = Section.BaseVertexIndex;
		Header.NumVertices = Section.NumVertices;

		const FClothPoseRange* Pose = Primitive->ClothPoses.FindByPredicate([&Section](const FClothPoseRange& Candidate)
		{
			return Candidate.ClothAssetIndex == Section.CorrespondClothAssetIndex;
		});
		const FClothBufferIndexMapping* IndexMapping = ClothIndexMappings.FindByPredicate([&Section](const FClothBufferIndexMapping& Candidate)
		{
			return Candidate.BaseVertexIndex == Section.BaseVertexIndex;
		});
		const int32 ClothLODBias = Pose ? LODIndex - Pose->SimulationLODIndex : INDEX_NONE;
		const bool bHasMapping = Pose
			&& IndexMapping
			&& HasContent(*Pose)
			&& ClothLODBias >= 0
			&& Section.ClothMappingDataLODs.IsValidIndex(ClothLODBias)
			&& !Section.ClothMappingDataLODs[ClothLODBias].IsEmpty();
		if (!bHasMapping)
		{
			continue;
		}

		constexpr uint32 BytesPerFloat2 = 2 * sizeof(float);
		Header.ClothToLocal = Pose->ClothToLocal;
		Header.PreviousClothToLocal = Pose->PreviousClothToLocal;
		Header.WorldScale = Primitive->ClothWorldScale;
		Header.BlendWeight = Primitive->ClothBlendWeight;
		Header.MappingOffset = IndexMapping->MappingOffset + IndexMapping->LODBiasStride * uint32(ClothLODBias);
		Header.PoseOffset = GetCurrentByteOffset(*Pose) / BytesPerFloat2;
		Header.PreviousPoseOffset = GetPreviousByteOffset(*Pose) / BytesPerFloat2;
		Header.NumInfluences = uint32(Section.ClothMappingDataLODs[0].Num()) / Section.NumVertices;
		Header.bHasPose = 1;
	}

	const uint32 NumSections = uint32(OutSections.Num()) - FirstSection;
	check(NumSections <= SKINNING_CACHE_MAX_CLOTH_SECTIONS_PER_ENTRY && FirstSection < (1u << (32 - SKINNING_CACHE_CLOTH_SECTION_COUNT_BITS)));
	return NumSections > 0 ? UE::HLSL::PackSkinningCacheClothSections(FirstSection, NumSections) : 0;
}

bool FSkinningDeformationInputs::AddPasses(FRDGBuilder& GraphBuilder)
{
	using namespace UE::DeformationInputs;

	const FDeformationInputsUpdate* Update = GraphBuilder.Blackboard.Get<FDeformationInputsUpdate>();
	if (!Update)
	{
		return false;
	}

	FFrameWork& Work = *Update->Work;

	TRACE_CPUPROFILER_EVENT_SCOPE(Skinning::AddDeformationInputPasses);
	RDG_EVENT_SCOPE_STAT(GraphBuilder, SkinningDeformationInputs, "SkinningDeformationInputs");

#if !UE_BUILD_SHIPPING
	CompleteReadbacks();
#endif

	// Without a stable buffer the storage sizes itself (and replaces its buffer) from the gathered ranges right away.
	if (!Storage.HasStableBuffer() || !Storage.GetBuffer())
	{
		Work.GatherTask.Wait();
	}

	Storage.Update(GraphBuilder);

	// Stats
	{
		const uint64 CommittedBytes = Storage.GetCommittedBytes();

		DEC_MEMORY_STAT_BY(STAT_SkinningDeformationInputs_Committed, ReportedCommittedBytes);
		INC_MEMORY_STAT_BY(STAT_SkinningDeformationInputs_Committed, CommittedBytes);
		ReportedCommittedBytes = CommittedBytes;

		CSV_CUSTOM_STAT(SkinningRasterCache, DeformationInputsCommittedMB, float(double(CommittedBytes) / (1024.0 * 1024.0)), ECsvCustomStatOp::Set);
	}

	FRDGBufferRef StorageBuffer = Storage.Register(GraphBuilder);
	if (!StorageBuffer)
	{
		return false;
	}

	const bool bViewChanged = ViewBuffer != Storage.GetBuffer();
	if (bViewChanged)
	{
		ViewBuffer = Storage.GetBuffer();
		MorphDeltaView = GraphBuilder.RHICmdList.CreateShaderResourceView(ViewBuffer, FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_FLOAT));
		ClothPoseView = GraphBuilder.RHICmdList.CreateShaderResourceView(ViewBuffer, FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_G32R32F));
	}

	FRDGBufferRef RangeBuffer = UE::SkinningCache::CreateDeferredStructuredUploadBuffer(GraphBuilder, TEXT("Skinning.MorphRanges"), Work.MorphRanges);
	FRDGBufferRef RangeGroupBuffer = UE::SkinningCache::CreateDeferredUploadBuffer(GraphBuilder, TEXT("Skinning.MorphRangeGroups"), Work.MorphRangeGroups);
	FRDGBufferRef AccumulateBuffer = UE::SkinningCache::CreateDeferredStructuredUploadBuffer(GraphBuilder, TEXT("Skinning.MorphAccumulates"), Work.MorphAccumulates);
	FRDGBufferRef AccumulateGroupBuffer = UE::SkinningCache::CreateDeferredUploadBuffer(GraphBuilder, TEXT("Skinning.MorphAccumulateGroups"), Work.MorphAccumulateGroups);

	FRDGBufferUAVRef MorphDeltaUAV = GraphBuilder.CreateUAV(StorageBuffer, PF_R32_UINT, ERDGUnorderedAccessViewFlags::SkipBarrier);
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const auto AddRangePass = [&GraphBuilder, StorageBuffer, RangeBuffer, RangeGroupBuffer, &Work](const auto& ComputeShader, FRDGEventName&& Name)
	{
		FClearMorphDeltasCS::FParameters* Parameters = GraphBuilder.AllocParameters<FClearMorphDeltasCS::FParameters>();
		Parameters->MorphDeltas = GraphBuilder.CreateUAV(StorageBuffer, PF_R32_UINT);
		Parameters->Ranges = GraphBuilder.CreateSRV(RangeBuffer);
		Parameters->RangeGroups = GraphBuilder.CreateSRV(RangeGroupBuffer, PF_R32_UINT);

		GraphBuilder.AddPass(
			MoveTemp(Name),
			Parameters,
			ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
			[Parameters, ComputeShader, &Work](FRHIComputeCommandList& RHICmdList)
		{
			const uint32 NumGroups = uint32(Work.MorphRangeGroups.Num());
			if (NumGroups == 0)
			{
				return;
			}

			Parameters->NumRangeGroups = NumGroups;
			FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, *Parameters, FComputeShaderUtils::GetGroupCountWrapped(NumGroups));
		});
	};

	// Cloth poses
	{
		FRDGBufferRef UploadBuffer = UE::SkinningCache::CreateDeferredUploadBuffer(GraphBuilder, TEXT("Skinning.ClothPoseUploads"), Work.ClothUploads);
		FRDGBufferRef ScatterBuffer = UE::SkinningCache::CreateDeferredStructuredUploadBuffer(GraphBuilder, TEXT("Skinning.ClothPoseScatters"), Work.ClothScatters);
		FRDGBufferRef ScatterGroupBuffer = UE::SkinningCache::CreateDeferredUploadBuffer(GraphBuilder, TEXT("Skinning.ClothPoseScatterGroups"), Work.ClothScatterGroups);

		FScatterClothPosesCS::FParameters* Parameters = GraphBuilder.AllocParameters<FScatterClothPosesCS::FParameters>();
		Parameters->ClothPoses = GraphBuilder.CreateUAV(StorageBuffer, PF_R32_FLOAT);
		Parameters->Uploads = GraphBuilder.CreateSRV(UploadBuffer, PF_R32_FLOAT);
		Parameters->Scatters = GraphBuilder.CreateSRV(ScatterBuffer);
		Parameters->ScatterGroups = GraphBuilder.CreateSRV(ScatterGroupBuffer, PF_R32_UINT);

		TShaderMapRef<FScatterClothPosesCS> ComputeShader(ShaderMap);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("ScatterClothPoses"),
			Parameters,
			ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
			[Parameters, ComputeShader, &Work](FRHIComputeCommandList& RHICmdList)
		{
			const uint32 NumGroups = uint32(Work.ClothScatterGroups.Num());
			if (NumGroups == 0)
			{
				return;
			}

			Parameters->NumScatterGroups = NumGroups;
			FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, *Parameters, FComputeShaderUtils::GetGroupCountWrapped(NumGroups));
		});
	}

	AddRangePass(TShaderMapRef<FClearMorphDeltasCS>(ShaderMap), RDG_EVENT_NAME("ClearMorphDeltas"));

	// Accumulation
	{
		FAccumulateMorphDeltasPassParameters* PassParameters = GraphBuilder.AllocParameters<FAccumulateMorphDeltasPassParameters>();
		PassParameters->MorphDeltas = MorphDeltaUAV;
		PassParameters->Ranges = GraphBuilder.CreateSRV(RangeBuffer);
		PassParameters->Accumulates = GraphBuilder.CreateSRV(AccumulateBuffer);
		PassParameters->AccumulateGroups = GraphBuilder.CreateSRV(AccumulateGroupBuffer, PF_R32_UINT);

		TShaderMapRef<FAccumulateMorphDeltasCS> ComputeShader(ShaderMap);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("AccumulateMorphDeltas"),
			PassParameters,
			ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
			[PassParameters, ComputeShader, &Work](FRHIComputeCommandList& RHICmdList)
		{
			FAccumulateMorphDeltasCS::FParameters Parameters;
			Parameters.MorphDeltas = PassParameters->MorphDeltas->GetRHI();
			Parameters.Ranges = PassParameters->Ranges->GetRHI();
			Parameters.Accumulates = PassParameters->Accumulates->GetRHI();
			Parameters.AccumulateGroups = PassParameters->AccumulateGroups->GetRHI();

			for (const FMorphAccumulateDispatch& Dispatch : Work.MorphAccumulateDispatches)
			{
				Parameters.MorphData = Dispatch.MorphData;
				Parameters.Precision = Dispatch.Precision;
				Parameters.FirstAccumulateGroup = Dispatch.FirstGroup;
				Parameters.NumAccumulateGroups = Dispatch.NumGroups;
				FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, FComputeShaderUtils::GetGroupCountWrapped(Dispatch.NumGroups));
			}
		});
	}

	AddRangePass(TShaderMapRef<FNormalizeMorphDeltasCS>(ShaderMap), RDG_EVENT_NAME("NormalizeMorphDeltas"));

#if !UE_BUILD_SHIPPING
	if (!ReadbackRequests.IsEmpty())
	{
		Work.GatherTask.Wait();
		ReadBackInputs(GraphBuilder, StorageBuffer);
	}
#endif

	GraphBuilder.UseExternalAccessMode(StorageBuffer, ERHIAccess::SRVMask, ERHIPipeline::All);
	return bViewChanged;
}

#if !UE_BUILD_SHIPPING
void FSkinningDeformationInputs::RequestDeformationInputReadback(int32 PrimitiveIndex, bool bRayTracing, TFunction<void(UE::DeformationInputs::FReadback&&)>&& OnReadback)
{
	if (PrimitiveIndex == INDEX_NONE)
	{
		OnReadback({});
		return;
	}

	ReadbackRequests.Add({ .OnReadback = MoveTemp(OnReadback), .PrimitiveIndex = PrimitiveIndex, .bRayTracing = bRayTracing });
}

void FSkinningDeformationInputs::ReadBackInputs(FRDGBuilder& GraphBuilder, FRDGBufferRef StorageBuffer)
{
	using namespace UE::DeformationInputs;

	for (FReadbackRequest& Request : ReadbackRequests)
	{
		const FPrimitive* Primitive = Primitives.IsValidIndex(Request.PrimitiveIndex) ? Primitives[Request.PrimitiveIndex].Get() : nullptr;
		if (!Primitive)
		{
			Request.OnReadback({});
			continue;
		}

		struct FCopy
		{
			uint32 SourceOffset = 0;
			uint32 NumFloats = 0;
		};

		TArray<FCopy, TInlineAllocator<4>> Copies;
		FPendingReadback& Pending = PendingReadbacks.AddDefaulted_GetRef();
		Pending.OnReadback = MoveTemp(Request.OnReadback);
		Pending.Readback = MakeUnique<FRHIGPUBufferReadback>(TEXT("Skinning.DeformationInputReadback"));
		Pending.Result.ClothWorldScale = Primitive->ClothWorldScale;
		Pending.Result.ClothBlendWeight = Primitive->ClothBlendWeight;

		{
			const bool bReadsRayTracingRange = Request.bRayTracing && HasContent(Primitive->RayTracingMorphDeltas);
			const FMorphDeltaRange& Range = bReadsRayTracingRange ? Primitive->RayTracingMorphDeltas : Primitive->RasterMorphDeltas;

			if (MorphDeltaView && HasContent(Range))
			{
				const uint32 NumFloats = Range.NumVertices * NumMorphDeltaFloats;

				Copies.Add({ .SourceOffset = GetCurrentByteOffset(Range) / sizeof(float), .NumFloats = NumFloats });
				Copies.Add({ .SourceOffset = GetPreviousByteOffset(Range) / sizeof(float), .NumFloats = NumFloats });
				Pending.NumMorphVertices = Range.NumVertices;
				Pending.Result.LODIndex = Range.LODIndex;
			}
		}

		for (const FClothPoseRange& Pose : Primitive->ClothPoses)
		{
			if (!HasContent(Pose))
			{
				continue;
			}

			UE::DeformationInputs::FClothPoseReadback& PoseReadback = Pending.Result.ClothPoses.AddDefaulted_GetRef();
			PoseReadback.ClothToLocal = Pose.ClothToLocal;
			PoseReadback.PreviousClothToLocal = Pose.PreviousClothToLocal;
			PoseReadback.ClothAssetIndex = Pose.ClothAssetIndex;
			PoseReadback.SimulationLODIndex = Pose.SimulationLODIndex;
			PoseReadback.Positions.SetNumUninitialized(Pose.NumSimulatedVertices);
			PoseReadback.Normals.SetNumUninitialized(Pose.NumSimulatedVertices);
			PoseReadback.PreviousPositions.SetNumUninitialized(Pose.NumSimulatedVertices);
			PoseReadback.PreviousNormals.SetNumUninitialized(Pose.NumSimulatedVertices);

			const uint32 NumPoseFloats = Pose.NumSimulatedVertices * NumClothPoseFloats;
			Copies.Add({ .SourceOffset = GetCurrentByteOffset(Pose) / sizeof(float), .NumFloats = NumPoseFloats });
			Copies.Add({ .SourceOffset = GetPreviousByteOffset(Pose) / sizeof(float), .NumFloats = NumPoseFloats });
		}

		uint32 NumCopyFloats = 0;
		for (const FCopy& Copy : Copies)
		{
			NumCopyFloats += Copy.NumFloats;
		}

		Pending.NumFloats = NumCopyFloats;
		if (NumCopyFloats == 0)
		{
			continue;
		}

		FRDGBufferRef CopyBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(NumCopyFloats * sizeof(float)), TEXT("Skinning.DeformationInputReadbackCopy"));
		uint32 DestinationFloat = 0;

		for (const FCopy& Copy : Copies)
		{
			AddCopyBufferPass(GraphBuilder, CopyBuffer, DestinationFloat * sizeof(float), StorageBuffer, Copy.SourceOffset * sizeof(float), Copy.NumFloats * sizeof(float));
			DestinationFloat += Copy.NumFloats;
		}

		AddEnqueueCopyPass(GraphBuilder, Pending.Readback.Get(), CopyBuffer, NumCopyFloats * sizeof(float));
	}

	ReadbackRequests.Reset();
}

void FSkinningDeformationInputs::CompleteReadbacks()
{
	for (int32 PendingIndex = PendingReadbacks.Num() - 1; PendingIndex >= 0; --PendingIndex)
	{
		FPendingReadback& Pending = PendingReadbacks[PendingIndex];
		const bool bIsReady = (Pending.NumFloats == 0) || Pending.Readback->IsReady();
		if (!bIsReady)
		{
			continue;
		}

		UE::DeformationInputs::FReadback& Result = Pending.Result;

		if (Pending.NumFloats > 0)
		{
			const float* Floats = static_cast<const float*>(Pending.Readback->Lock(Pending.NumFloats * sizeof(float)));
			const uint32 NumMorphFloats = Pending.NumMorphVertices * UE::DeformationInputs::NumMorphDeltaFloats;

			Result.PositionDeltas.SetNumUninitialized(Pending.NumMorphVertices);
			Result.TangentZDeltas.SetNumUninitialized(Pending.NumMorphVertices);
			Result.PreviousPositionDeltas.SetNumUninitialized(Pending.NumMorphVertices);

			for (uint32 VertexIndex = 0; VertexIndex < Pending.NumMorphVertices; ++VertexIndex)
			{
				const float* Current = Floats + VertexIndex * UE::DeformationInputs::NumMorphDeltaFloats;
				const float* Previous = Current + NumMorphFloats;

				Result.PositionDeltas[VertexIndex] = FVector3f(Current[0], Current[1], Current[2]);
				Result.TangentZDeltas[VertexIndex] = FVector3f(Current[3], Current[4], Current[5]);
				Result.PreviousPositionDeltas[VertexIndex] = FVector3f(Previous[0], Previous[1], Previous[2]);
			}

			const float* PoseFloats = Floats + 2 * NumMorphFloats;
			for (UE::DeformationInputs::FClothPoseReadback& Pose : Result.ClothPoses)
			{
				for (int32 VertexIndex = 0; VertexIndex < Pose.Positions.Num(); ++VertexIndex)
				{
					Pose.Positions[VertexIndex] = FVector3f(PoseFloats[0], PoseFloats[1], PoseFloats[2]);
					Pose.Normals[VertexIndex] = FVector3f(PoseFloats[3], PoseFloats[4], PoseFloats[5]);
					PoseFloats += UE::DeformationInputs::NumClothPoseFloats;
				}

				for (int32 VertexIndex = 0; VertexIndex < Pose.PreviousPositions.Num(); ++VertexIndex)
				{
					Pose.PreviousPositions[VertexIndex] = FVector3f(PoseFloats[0], PoseFloats[1], PoseFloats[2]);
					Pose.PreviousNormals[VertexIndex] = FVector3f(PoseFloats[3], PoseFloats[4], PoseFloats[5]);
					PoseFloats += UE::DeformationInputs::NumClothPoseFloats;
				}
			}

			Pending.Readback->Unlock();
		}

		Pending.OnReadback(MoveTemp(Result));
		PendingReadbacks.RemoveAtSwap(PendingIndex);
	}
}
#endif
