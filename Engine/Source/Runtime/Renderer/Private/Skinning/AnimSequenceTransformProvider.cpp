// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimSequenceTransformProvider.h"
#include "Animation/AnimBoneCompressionCodec.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceDecompressionContext.h"
#include "Animation/AttributesRuntime.h"
#include "Animation/SkeletonRemapping.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "Animation/Skeleton.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "AnimationRuntime.h"
#include "AnimEncoding.h"
#include "ComponentRecreateRenderStateContext.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "ScenePrivate.h"
#include "SceneView.h"
#include "SkeletalRenderPublic.h"
#include "SkinningDefinitions.h"
#include "RendererModule.h"

DECLARE_STATS_GROUP(TEXT("AnimSequenceTransformProvider"), STATGROUP_AnimSequenceTransformProvider, STATCAT_Advanced);

DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Sequences"), STAT_AnimSequenceTransformProvider_Sequences, STATGROUP_AnimSequenceTransformProvider);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Mappings"), STAT_AnimSequenceTransformProvider_Mappings, STATGROUP_AnimSequenceTransformProvider);

DECLARE_MEMORY_STAT(TEXT("Sequence Transform Buffer"), STAT_AnimSequenceTransformProvider_SequenceTransformMemory, STATGROUP_AnimSequenceTransformProvider);
DECLARE_MEMORY_STAT(TEXT("Retargeting Data Buffer"), STAT_AnimSequenceTransformProvider_RetargetingDataMemory, STATGROUP_AnimSequenceTransformProvider);
DECLARE_MEMORY_STAT(TEXT("Leaf Bone Path Buffer"), STAT_AnimSequenceTransformProvider_LeafBonePathMemory, STATGROUP_AnimSequenceTransformProvider);

DECLARE_DWORD_COUNTER_STAT(TEXT("Active Tracks"), STAT_AnimSequenceTransformProvider_ActiveTracks, STATGROUP_AnimSequenceTransformProvider);
DECLARE_DWORD_COUNTER_STAT(TEXT("Evaluate Blocks"), STAT_AnimSequenceTransformProvider_EvaluateBlocks, STATGROUP_AnimSequenceTransformProvider);
DECLARE_DWORD_COUNTER_STAT(TEXT("Evaluate Blend Blocks"), STAT_AnimSequenceTransformProvider_EvaluateBlendBlocks, STATGROUP_AnimSequenceTransformProvider);
DECLARE_DWORD_COUNTER_STAT(TEXT("Current Transform Updates"), STAT_AnimSequenceTransformProvider_CurrentTransformUpdates, STATGROUP_AnimSequenceTransformProvider);
DECLARE_DWORD_COUNTER_STAT(TEXT("Previous Transform Updates"), STAT_AnimSequenceTransformProvider_PreviousTransformUpdates, STATGROUP_AnimSequenceTransformProvider);
DECLARE_DWORD_COUNTER_STAT(TEXT("Sequence Frame Uploads"), STAT_AnimSequenceTransformProvider_SequenceFrameUploads, STATGROUP_AnimSequenceTransformProvider);

DECLARE_GPU_STAT(AnimSequenceTransformProvider);

static FGuid AnimSequenceGPUProviderId(ANIM_SEQUENCE_GPU_TRANSFORM_PROVIDER_GUID);
static FGuid AnimSequenceCPUProviderId(ANIM_SEQUENCE_CPU_TRANSFORM_PROVIDER_GUID);

IMPLEMENT_SCENE_EXTENSION(FAnimSequenceTransformProvider);

static TAutoConsoleVariable<float> CVarAnimSequenceTransformProviderTimeScale(
	TEXT("r.AnimSequenceTransformProvider.TimeScale"),
	1.0f,
	TEXT(""),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarAnimSequenceTransformProviderGPU(
	TEXT("r.AnimSequenceTransformProvider.GPU"),
	false,
	TEXT(""),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InVariable)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarAnimSequenceTransformProviderUploadBudget(
	TEXT("r.AnimSequenceTransformProvider.UploadBudget"),
	32,
	TEXT("Maximum number of sequence frames to upload per frame across all sequences.\n")
	TEXT("Higher values reduce time to full quality but increase per-frame cost."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarAnimSequenceTransformProviderMaxSampleRateLevels(
	TEXT("r.AnimSequenceTransformProvider.MaxSampleRateLevels"),
	3,
	TEXT("Number of sample rate levels for progressive sequence upload.\n")
	TEXT("1 = no progressive upload (full rate immediately)\n")
	TEXT("2 = two levels (half rate, then full)\n")
	TEXT("3 = three levels (quarter, half, full) [default]"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InVariable)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarAnimSequenceTransformProviderForceSampleRateLevel(
	TEXT("r.AnimSequenceTransformProvider.ForceSampleRateLevel"),
	-1,
	TEXT("Force a minimum sample rate level for debugging.\n")
	TEXT("-1 = disabled (use actual completed level)\n")
	TEXT("0 = full rate\n")
	TEXT("1 = half rate\n")
	TEXT("2 = quarter rate"),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarAnimSequenceTransformProviderForceSampleRate(
	TEXT("r.AnimSequenceTransformProvider.ForceSampleRate"),
	-1,
	TEXT("Force a specific sample rate for every anim sequence in frames. Clamped from 0 to the sequence sample rate.\n"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InVariable)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

FFrameRate GetAnimSequenceSampleRate(const UAnimSequence* AnimSequence)
{
	const int32 ForcedSampleRate = CVarAnimSequenceTransformProviderForceSampleRate.GetValueOnRenderThread();
	if (ForcedSampleRate > 0)
	{
		FFrameRate SampleRate(ForcedSampleRate, 1);
		SampleRate.Numerator = FMath::Min(SampleRate.Numerator, AnimSequence->GetSamplingFrameRate().Numerator);
		return SampleRate;
	}
	return AnimSequence->GetSamplingFrameRate();
}

uint32 GetMaxSampleRateLevels(uint32 NumFrames)
{
	if (NumFrames <= 1)
	{
		return 1;
	}

	const uint32 MaxLevels = FMath::Max(1, CVarAnimSequenceTransformProviderMaxSampleRateLevels.GetValueOnRenderThread());

	return FMath::Min(MaxLevels, FMath::FloorLog2(NumFrames - 1) + 1);
}

uint32 FAnimSequenceTransformProvider::FSequence::GetSampleStep() const
{
	const uint32 ForcedSampleRateLevel = CVarAnimSequenceTransformProviderForceSampleRateLevel.GetValueOnRenderThread();
	uint32 SampleRateLevel = ForcedSampleRateLevel != INDEX_NONE ? ForcedSampleRateLevel : CurrentSampleRateLevel;
	return 1u << FMath::Clamp<uint32>(SampleRateLevel, CurrentSampleRateLevel, NumSampleRateLevels - 1);
}

void FAnimSequenceTransformProvider::FSequence::GetKeyIndicesFromTime(int32& OutKey0, int32& OutKey1, float& OutAlpha, float Time) const
{
	const auto AlignDown = [] (int32 Value, int32 Alignment)
	{
		return (Value / Alignment) * Alignment;
	};

	const int32 Step = GetSampleStep();
	const float ExactFrame = Time * NumFrames / PlayLength;
	const int32 LastAlignedFrame = AlignDown((int32)NumFrames - 1, Step);

	OutKey0  = FMath::Min(AlignDown((int32)ExactFrame, Step), LastAlignedFrame);
	OutKey1  = FMath::Min(OutKey0 + Step, LastAlignedFrame);
	OutAlpha = OutKey1 > OutKey0 ? (ExactFrame - (float)OutKey0) / (float)Step : 0.0f;
}

class FEvaluateAnimSequenceCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FEvaluateAnimSequenceCS);
	SHADER_USE_PARAMETER_STRUCT(FEvaluateAnimSequenceCS, FGlobalShader);

	static constexpr uint32 BonesPerGroup = 64u;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("BONES_PER_GROUP"), BonesPerGroup);

		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, RetargetingDataBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, SequenceTransformBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, EvaluateBlockHeaderBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, LocalSpaceTransformBufferUAV)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FEvaluateAnimSequenceCS, "/Engine/Private/Skinning/AnimSequenceTransformProvider.usf", "EvaluateAnimSequenceCS", SF_Compute);

class FEvaluateAnimSequenceBlendCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FEvaluateAnimSequenceBlendCS);
	SHADER_USE_PARAMETER_STRUCT(FEvaluateAnimSequenceBlendCS, FGlobalShader);

	static constexpr uint32 BonesPerGroup = 64u;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("BONES_PER_GROUP"), BonesPerGroup);

		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, RetargetingDataBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, SequenceTransformBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, EvaluateBlockHeaderBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, LocalSpaceTransformBufferUAV)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FEvaluateAnimSequenceBlendCS, "/Engine/Private/Skinning/AnimSequenceTransformProvider.usf", "EvaluateAnimSequenceBlendCS", SF_Compute);

class FConcatenateLocalToGlobalCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FConcatenateLocalToGlobalCS);
	SHADER_USE_PARAMETER_STRUCT(FConcatenateLocalToGlobalCS, FGlobalShader);

	static constexpr uint32 BonesPerGroup = FEvaluateAnimSequenceCS::BonesPerGroup;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("BONES_PER_GROUP"), BonesPerGroup);

		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, LocalSpaceTransformBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, ConcatenateBlockHeaderBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, LeafBonePathBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, GlobalSpaceTransformBufferUAV)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FConcatenateLocalToGlobalCS, "/Engine/Private/Skinning/AnimSequenceTransformProvider.usf", "ConcatenateLocalToGlobalCS", SF_Compute);

class FScatterTransformsCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FScatterTransformsCS);
	SHADER_USE_PARAMETER_STRUCT(FScatterTransformsCS, FGlobalShader);

	static constexpr uint32 BonesPerGroup = FEvaluateAnimSequenceCS::BonesPerGroup;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("BONES_PER_GROUP"), BonesPerGroup);

		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, GlobalSpaceTransformBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, SequenceTransformBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, BoneMapBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, ScatterBlockHeaderBuffer)
		SHADER_PARAMETER_RDG_COMPRESSED_BONE_TRANSFORM_UAV(SkinningTransformBufferUAV)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FScatterTransformsCS, "/Engine/Private/Skinning/AnimSequenceTransformProvider.usf", "ScatterTransformsCS", SF_Compute);

FAnimSequenceTransformProvider::FProxyUserData::FProxyUserData(FAnimSequenceTransformProviderProxy* Proxy)
	: Tracks(Proxy->GetTracks())
	, SceneExtensionProxy(*Proxy->GetSceneExtensionProxy())
	, TransformStorageMode(SceneExtensionProxy.GetBoneTransformStorageMode())
{}

FAnimSequenceTransformProvider::FAnimSequenceTransformProvider(FScene& InScene)
	: ISceneExtension(InScene)
	, SequenceTransformPersistentBuffer(0, TEXT("AnimSequenceTransformProvider.SequenceTransformBuffer"))
	, RetargetingDataPersistentBuffer(0, TEXT("AnimSequenceTransformProvider.RetargetingDataBuffer"))
	, LeafBonePathPersistentBuffer(0, TEXT("AnimSequenceTransformProvider.LeafBonePathBuffer"))
{}

bool FAnimSequenceTransformProvider::ShouldCreateExtension(FScene& InScene)
{
	return IsGPUSkinSceneExtensionEnabled();
}

void FAnimSequenceTransformProvider::InitExtension(FScene& InScene)
{
	if (auto TransformProvider = InScene.GetExtensionPtr<FSkinningTransformProvider>())
	{
		// Register GPU transform provider
		TransformProvider->RegisterProvider(
			AnimSequenceGPUProviderId,
			FSkinningTransformProvider::FOnProvideTransforms::CreateRaw(this, &FAnimSequenceTransformProvider::ProvideGPUTransforms),
			false /* Use skeleton batching */
		);

		// Register CPU transform provider
		TransformProvider->RegisterProvider(
			AnimSequenceCPUProviderId,
			FSkinningTransformProvider::FOnProvideTransforms::CreateRaw(this, &FAnimSequenceTransformProvider::ProvideCPUTransforms),
			false /* Use skeleton batching */
		);
	}
}

void FAnimSequenceTransformProvider::BuildBoneTables(
	FBoneTables& BoneTables,
	EBoneTransformStorageMode TransformStorageMode,
	const USkinnedAsset* SkinnedMesh,
	const FSkeletalMeshLODRenderData& LODRenderData)
{
	const USkeleton* TargetSkeleton = SkinnedMesh->GetSkeleton();
	const FReferenceSkeleton& MeshRefSkeleton = SkinnedMesh->GetRefSkeleton();
	const FReferenceSkeleton& TargetSkeletonRefSkeleton = TargetSkeleton->GetReferenceSkeleton();
	const int32 NumMeshBones = MeshRefSkeleton.GetRawBoneNum();
	const int32 NumCompactBones = LODRenderData.RequiredBones.Num();

	BoneTables.MeshToCompact.Init(INDEX_NONE, NumMeshBones);
	BoneTables.CompactToMesh.SetNumUninitialized(NumCompactBones);
	BoneTables.CompactToParent.SetNumUninitialized(NumCompactBones);
	BoneTables.CompactToTargetSkeleton.SetNumUninitialized(NumCompactBones);
	BoneTables.NumMeshBones = NumMeshBones;
	BoneTables.NumTransforms = NumMeshBones;
	BoneTables.NumCompactBones = NumCompactBones;

	for (int32 CompactBoneIndex = 0; CompactBoneIndex < NumCompactBones; ++CompactBoneIndex)
	{
		BoneTables.MeshToCompact[LODRenderData.RequiredBones[CompactBoneIndex]] = CompactBoneIndex;
	}

	for (int32 CompactBoneIndex = 0; CompactBoneIndex < NumCompactBones; ++CompactBoneIndex)
	{
		const int32 MeshBoneIndex = LODRenderData.RequiredBones[CompactBoneIndex];
		BoneTables.CompactToMesh[CompactBoneIndex] = MeshBoneIndex;

		const int32 MeshParentBoneIndex = MeshRefSkeleton.GetParentIndex(MeshBoneIndex);
		const int32 CompactParentBoneIndex = MeshParentBoneIndex != INDEX_NONE
			? BoneTables.MeshToCompact[MeshParentBoneIndex]
			: INDEX_NONE;
		BoneTables.CompactToParent[CompactBoneIndex] = CompactParentBoneIndex;

		const FName BoneName = MeshRefSkeleton.GetBoneName(MeshBoneIndex);
		const int32 TargetSkeletonBoneIndex = TargetSkeletonRefSkeleton.FindBoneIndex(BoneName);
		BoneTables.CompactToTargetSkeleton[CompactBoneIndex] = TargetSkeletonBoneIndex;
	}

	if (TransformStorageMode == EBoneTransformStorageMode::BoneMap)
	{
		TConstArrayView<FSkelMeshRenderSection> Sections = LODRenderData.RenderSections;
		uint32 NumTransforms = 0;

		for (const FSkelMeshRenderSection& Section : Sections)
		{
			if (Section.IsValid())
			{
				NumTransforms += Section.BoneMap.Num();
			}
		}

		BoneTables.TransformToMesh.Empty(NumTransforms);

		for (const FSkelMeshRenderSection& Section : Sections)
		{
			if (Section.IsValid())
			{
				BoneTables.TransformToMesh.Append(Section.BoneMap);
			}
		}

		BoneTables.NumTransforms = NumTransforms;
	}
}

void FAnimSequenceTransformProvider::BuildRetargetingTables(
	FRetargetingTables& RetargetingTables,
	USkeleton* AnimSkeleton,
	const USkinnedAsset* MeshAsset,
	const FBoneTables& BoneTables)
{
	const USkeleton* TargetSkeleton = MeshAsset->GetSkeleton();
	const FReferenceSkeleton& MeshRefSkeleton = MeshAsset->GetRefSkeleton();
	const FReferenceSkeleton& TargetSkeletonRefSkeleton = TargetSkeleton->GetReferenceSkeleton();

	const TArray<FTransform>& AnimRefPose = AnimSkeleton->GetRefLocalPoses();
	const TArray<FTransform>& MeshRefPose = MeshRefSkeleton.GetRefBonePose();
	const bool bUseSourceRetargetModes = TargetSkeleton->GetUseRetargetModesFromCompatibleSkeleton();

	const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(AnimSkeleton, TargetSkeleton);
	const bool bRequiresRefPoseRetarget = SkeletonRemapping.IsValid() && SkeletonRemapping.RequiresReferencePoseRetarget();
	const uint32 NumAnimBones = AnimSkeleton->GetReferenceSkeleton().GetRawBoneNum();

	RetargetingTables.Mode.Reset(BoneTables.NumCompactBones);
	RetargetingTables.Transform.Reset(BoneTables.NumCompactBones);
	RetargetingTables.AnimToCompact.Init(INDEX_NONE, NumAnimBones);
	RetargetingTables.bRequiresRefPoseRetarget = bRequiresRefPoseRetarget;

	if (bRequiresRefPoseRetarget)
	{
		RetargetingTables.RefPoseRetargetQuats.Reset(BoneTables.NumCompactBones);
	}

	for (uint32 CompactBoneIndex = 0; CompactBoneIndex < BoneTables.NumCompactBones; ++CompactBoneIndex)
	{
		EBoneTranslationRetargetingMode::Type Mode = EBoneTranslationRetargetingMode::Animation;

		const int32 MeshBoneIndex = BoneTables.CompactToMesh[CompactBoneIndex];
		const int32 TargetSkeletonBoneIndex = BoneTables.CompactToTargetSkeleton[CompactBoneIndex];
		
		const int32 AnimBoneIndex = TargetSkeletonBoneIndex != INDEX_NONE && SkeletonRemapping.IsValid()
			? SkeletonRemapping.GetSourceSkeletonBoneIndex(TargetSkeletonBoneIndex)
			: TargetSkeletonBoneIndex;

		const FTransform& MeshRefTransform = MeshRefPose[MeshBoneIndex];
		TTuple<FQuat, FQuat> RefPoseRetargetQuats(FQuat::Identity, FQuat::Identity);
		FTransform3f Transform;

		if (AnimBoneIndex != INDEX_NONE)
		{
			if (bRequiresRefPoseRetarget)
			{
				RefPoseRetargetQuats = SkeletonRemapping.GetRetargetingQuaternions(TargetSkeletonBoneIndex);
			}

			Mode = FAnimationRuntime::GetBoneTranslationRetargetingMode(
				bUseSourceRetargetModes,
				AnimBoneIndex,
				TargetSkeletonBoneIndex,
				AnimSkeleton,
				TargetSkeleton,
				false);

			if (MeshBoneIndex == 0)
			{
				// Lock root bone translation to disable root motion.
				Mode = EBoneTranslationRetargetingMode::Skeleton;
			}

			const FTransform& AnimRefTransform = AnimRefPose[AnimBoneIndex];

			switch (Mode)
			{
				case EBoneTranslationRetargetingMode::Animation:
					break;
				case EBoneTranslationRetargetingMode::Skeleton:
					Transform.SetTranslation(FVector3f(MeshRefTransform.GetTranslation()));
					if (MeshBoneIndex == 0)
					{
						Transform.SetRotation(FQuat4f(MeshRefTransform.GetRotation()));
					}
					break;
				case EBoneTranslationRetargetingMode::AnimationScaled:
				{
					const float AnimTranslationLength = AnimRefTransform.GetTranslation().Size();
					const float MeshTranslationLength = MeshRefTransform.GetTranslation().Size();
					if (AnimTranslationLength > UE_KINDA_SMALL_NUMBER)
					{
						Transform.SetScale3D(FVector3f(MeshTranslationLength / AnimTranslationLength));
					}
				}
				break;
				case EBoneTranslationRetargetingMode::AnimationRelative:
				{
					FTransform RetargetedAnimRefTransform = AnimRefTransform;

					if (bRequiresRefPoseRetarget)
					{
						FQuat RetargetedRotation = RefPoseRetargetQuats.Get<0>() * AnimRefTransform.GetRotation() * RefPoseRetargetQuats.Get<1>();
						RetargetedRotation.Normalize();
						RetargetedAnimRefTransform.SetRotation(RetargetedRotation);
						RetargetedAnimRefTransform.SetTranslation(RefPoseRetargetQuats.Get<0>().RotateVector(AnimRefTransform.GetTranslation()));
					}

					FQuat DeltaRotation = RetargetedAnimRefTransform.GetRotation().Inverse() * MeshRefTransform.GetRotation();
					DeltaRotation.Normalize();

					const float ReciprocalScale = FMath::Abs(RetargetedAnimRefTransform.GetScale3D().X) < UE_SMALL_NUMBER ? 0.0f : RetargetedAnimRefTransform.GetScale3D().X;

					Transform.SetRotation(FQuat4f(DeltaRotation));
					Transform.SetTranslation(FVector3f(MeshRefTransform.GetTranslation() - RetargetedAnimRefTransform.GetTranslation()));
					Transform.SetScale3D(FVector3f(MeshRefTransform.GetScale3D().X * ReciprocalScale));
				}
				break;
				case EBoneTranslationRetargetingMode::OrientAndScale:
				{
					const FVector AnimTranslation = AnimRefTransform.GetTranslation();
					const FVector MeshTranslation = MeshRefTransform.GetTranslation();

					if (!AnimTranslation.Equals(MeshTranslation, BONE_TRANS_RT_ORIENT_AND_SCALE_PRECISION))
					{
						const float AnimTranslationLength = AnimTranslation.Size();
						const float MeshTranslationLength = MeshTranslation.Size();

						if (!FMath::IsNearlyZero(AnimTranslationLength * MeshTranslationLength))
						{
							const FVector AnimDir = AnimTranslation / AnimTranslationLength;
							const FVector MeshDir = MeshTranslation / MeshTranslationLength;
							const FQuat DeltaRotation = FQuat::FindBetweenNormals(AnimDir, MeshDir);
							const float Scale = MeshTranslationLength / AnimTranslationLength;

							Transform.SetRotation(FQuat4f(DeltaRotation));
							Transform.SetScale3D(FVector3f(Scale));
						}
					}
				}
				break;
			}

			RetargetingTables.AnimToCompact[AnimBoneIndex] = CompactBoneIndex;
		}
		else
		{
			Transform = FTransform3f(MeshRefTransform);
		}

		if (bRequiresRefPoseRetarget)
		{
			RetargetingTables.RefPoseRetargetQuats.Emplace(TTuple<FQuat4f, FQuat4f>(RefPoseRetargetQuats.Get<0>(), RefPoseRetargetQuats.Get<1>()));
		}

		RetargetingTables.Mode.Emplace(Mode);
		RetargetingTables.Transform.Emplace(Transform);
		RetargetingTables.CompactToAnim.Emplace(AnimBoneIndex);
	}
}

void FAnimSequenceTransformProvider::BuildLeafBonePathData(FLeafBonePathData& OutData, const FBoneTables& BoneTables)
{
	const int32 NumBones = BoneTables.NumCompactBones;

	struct FBoneData
	{
		uint16 Depth    : 14 = 0;
		uint16 bIsLeaf  : 1  = 1;
		uint16 bIsOwned : 1  = 0;
	};

	TArray<FBoneData, FConcurrentLinearArrayAllocator> BoneDatas;
	BoneDatas.SetNum(NumBones);
	int32 NumLeafBones = NumBones;

	for (int32 ChildIndex = 1; ChildIndex < NumBones; ++ChildIndex)
	{
		const int32 ParentIndex = BoneTables.CompactToParent[ChildIndex];
		if (ParentIndex != INDEX_NONE)
		{
			FBoneData& ParentBone = BoneDatas[ParentIndex];
			FBoneData& ChildBone  = BoneDatas[ChildIndex];

			if (ParentBone.bIsLeaf)
			{
				ParentBone.bIsLeaf = 0;
				NumLeafBones--;
			}

			ChildBone.Depth = ParentBone.Depth + 1;
		}
	}

	int32 NumPathNodes = 0;
	for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
	{
		if (BoneDatas[BoneIndex].bIsLeaf)
		{
			NumPathNodes += BoneDatas[BoneIndex].Depth;
		}
	}

	const uint32 OffsetTableSize = NumLeafBones;
	const uint32 HeadersSize = NumLeafBones;
	const uint32 TotalSize = OffsetTableSize + HeadersSize + NumPathNodes;

	OutData.Buffer.SetNumUninitialized(TotalSize);
	OutData.NumLeafBones = NumLeafBones;

	uint32* OffsetTable = OutData.Buffer.GetData();
	uint32* PathData = OutData.Buffer.GetData() + OffsetTableSize;

	int32 LeafIndex = 0;
	uint32 PathDataOffset = OffsetTableSize * sizeof(uint32);

	for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
	{
		if (!BoneDatas[BoneIndex].bIsLeaf)
		{
			continue;
		}

		const uint16 Depth = BoneDatas[BoneIndex].Depth;

		OffsetTable[LeafIndex] = PathDataOffset;

		FBoneData& RootBone = BoneDatas[0];
		const bool bIsRootOwned = !RootBone.bIsOwned;
		RootBone.bIsOwned = 1;

		UE::HLSL::FLeafBonePathHeader* Header = reinterpret_cast<UE::HLSL::FLeafBonePathHeader*>(PathData);
		Header->PathDepth = Depth;
		Header->bIsRootOwned = bIsRootOwned;
		PathData++;
		PathDataOffset += sizeof(uint32);

		// Write path nodes in reverse (root -> leaf), skipping root
		if (Depth > 0)
		{
			UE::HLSL::FLeafBonePathNode* Nodes = reinterpret_cast<UE::HLSL::FLeafBonePathNode*>(PathData);

			int32 CurrentNodeIndex = Depth - 1;
			int32 CurrentBoneIndex = BoneIndex;

			while (CurrentNodeIndex >= 0)
			{
				check(CurrentBoneIndex != INDEX_NONE);

				FBoneData& CurrentBone = BoneDatas[CurrentBoneIndex];

				UE::HLSL::FLeafBonePathNode& Node = Nodes[CurrentNodeIndex];
				Node.BoneIndex = CurrentBoneIndex;
				Node.bIsLeaf   = CurrentBone.bIsLeaf;
				Node.bIsOwned  = !CurrentBone.bIsOwned;
				CurrentBone.bIsOwned = 1;

				CurrentBoneIndex = BoneTables.CompactToParent[CurrentBoneIndex];
				CurrentNodeIndex--;
			}

			PathData += Depth;
			PathDataOffset += Depth * sizeof(uint32);
		}

		LeafIndex++;
	}
}

void FAnimSequenceTransformProvider::RegisterProxy(FAnimSequenceTransformProviderProxy* Proxy)
{
	TConstArrayView<FAnimSequenceTransformProviderSequence> ProviderSequences = Proxy->GetSequences();
	FInstancedSkinningSceneExtensionProxy* ExtensionProxy = Proxy->GetSceneExtensionProxy();
	const USkinnedAsset* SkinnedAsset = ExtensionProxy->GetSkinnedAsset();
	const FSkeletalMeshRenderData* RenderData = SkinnedAsset->GetResourceForRendering();
	const FSkeletalMeshObject* MeshObject = ExtensionProxy->GetMeshObject();
	TConstArrayView<FMatrix44f> InvGlobalRefPoseTransforms = SkinnedAsset->GetRefBasesInvMatrix();

	FProxyUserData* ProxyUserData = new FProxyUserData(Proxy);
	ProxyUserData->Sequences.Reserve(ProviderSequences.Num());
	ProxyUserData->SequenceToMappingTable.Reserve(ProviderSequences.Num());
	ProxyUserData->NumMeshBones = InvGlobalRefPoseTransforms.Num();
	ProxyUserData->MinLODLevel = MeshObject->MinLODLevel;

	const int32 MinLODIndex = MeshObject->MinLODLevel;
	const int32 NumLODs = RenderData->LODRenderData.Num();
	ProxyUserData->LODs.SetNum(NumLODs);
	ProxyUserData->SequenceToMappingTable.Reserve(ProviderSequences.Num() * NumLODs);

	for (int32 LODIndex = MinLODIndex; LODIndex < NumLODs; ++LODIndex)
	{
		FProxyUserData::FLOD& LOD = ProxyUserData->LODs[LODIndex];
		BuildBoneTables(LOD.BoneTables, ExtensionProxy->GetBoneTransformStorageMode(), SkinnedAsset, RenderData->LODRenderData[LODIndex]);
		BuildLeafBonePathData(LOD.LeafBonePathData, LOD.BoneTables);
	}

	ProxyUserDatasToUpload.Emplace(ProxyUserData);

	for (const FAnimSequenceTransformProviderSequence& ProviderSequence : ProviderSequences)
	{
		const UAnimSequence* AnimSequence = ProviderSequence.Sequence.Get();
		USkeleton* SourceSkeleton = AnimSequence->GetSkeleton();

		const FSequenceRegistryKey SequenceRegistryKey(AnimSequence);

		TUniquePtr<FSequence>& Sequence = SequenceRegistry.FindOrAdd(SequenceRegistryKey);
		if (!Sequence)
		{
			Sequence = MakeUnique<FSequence>();

			Sequence->RegistryKey            = SequenceRegistryKey;
			Sequence->Sequence               = AnimSequence;
			Sequence->PlayLength             = AnimSequence->GetPlayLength();
			Sequence->SampleRate             = GetAnimSequenceSampleRate(AnimSequence);
			Sequence->NumFrames              = Sequence->SampleRate.AsFrameTime(Sequence->PlayLength).RoundToFrame().Value;
			Sequence->NumAnimBones           = SourceSkeleton->GetReferenceSkeleton().GetRawBoneNum();
			Sequence->NumSampleRateLevels    = GetMaxSampleRateLevels(Sequence->NumFrames);
			Sequence->CurrentSampleRateLevel = Sequence->NumSampleRateLevels;
			Sequence->TargetSampleRateLevel  = Sequence->NumSampleRateLevels - 1;
			Sequence->NextFrameToUpload      = 0;
			Sequence->FramesRequested.Init(false, Sequence->NumFrames);
			Sequence->FramesUploaded.Init(false, Sequence->NumFrames);
			Sequence->NumFramesRequested     = 0;
			Sequence->NumFramesUploaded      = 0;

			check(!SequencesToUpload.Contains(Sequence.Get()));
			SequencesToUpload.AddUnique(Sequence.Get());

			INC_DWORD_STAT(STAT_AnimSequenceTransformProvider_Sequences);
		}
		++Sequence->RefCount;

		for (int32 LODIndex = 0; LODIndex < MinLODIndex; ++LODIndex)
		{
			ProxyUserData->SequenceToMappingTable.Emplace(nullptr);
		}

		for (int32 LODIndex = MinLODIndex; LODIndex < NumLODs; ++LODIndex)
		{
			const FMappingRegistryKey MappingRegistryKey(SourceSkeleton, SkinnedAsset, LODIndex);
			TUniquePtr<FMapping>& Mapping = MappingRegistry.FindOrAdd(MappingRegistryKey);
			if (!Mapping)
			{
				Mapping = MakeUnique<FMapping>();

				const FProxyUserData::FLOD& LOD = ProxyUserData->LODs[LODIndex];
				Mapping->SourceSkeleton  = SourceSkeleton;
				Mapping->SkinnedAsset    = SkinnedAsset;
				Mapping->NumMeshBones    = ProxyUserData->NumMeshBones;
				Mapping->LODIndex        = LODIndex;
				Mapping->NumCompactBones = LOD.BoneTables.NumCompactBones;
				BuildRetargetingTables(Mapping->RetargetingTables, SourceSkeleton, SkinnedAsset, LOD.BoneTables);

				Mapping->InvGlobalRefPoseTransforms.Reserve(Mapping->NumCompactBones);
				for (uint32 CompactBoneIndex = 0; CompactBoneIndex < Mapping->NumCompactBones; ++CompactBoneIndex)
				{
					const int32 MeshBoneIndex = LOD.BoneTables.CompactToMesh[CompactBoneIndex];
					const FMatrix44f& InvGlobalRefPose = InvGlobalRefPoseTransforms[MeshBoneIndex];
					Mapping->InvGlobalRefPoseTransforms.Emplace(InvGlobalRefPose);
				}

				MappingsToUpload.Add(Mapping.Get());

				INC_DWORD_STAT(STAT_AnimSequenceTransformProvider_Mappings);
			}
			++Mapping->RefCount;
			ProxyUserData->Mappings.AddUnique(Mapping.Get());
			ProxyUserData->SequenceToMappingTable.Emplace(Mapping.Get());
		}

		ProxyUserData->Sequences.Emplace(Sequence.Get());
	}

	ExtensionProxy->SetUserData(ProxyUserData);
}

void FAnimSequenceTransformProvider::UnregisterProxy(FAnimSequenceTransformProviderProxy* Proxy)
{
	FInstancedSkinningSceneExtensionProxy* ExtensionProxy = Proxy->GetSceneExtensionProxy();

	FProxyUserData* ProxyUserData = static_cast<FProxyUserData*>(ExtensionProxy->GetUserData());
	check(ProxyUserData);
	ExtensionProxy->SetUserData(nullptr);

	ProxyUserDatasToUpload.RemoveSingleSwap(ProxyUserData);

	for (FProxyUserData::FLOD& LOD : ProxyUserData->LODs)
	{
		if (LOD.LeafBonePathBufferAllocation.IsValid())
		{
			LeafBonePathAllocator.Free(LOD.LeafBonePathBufferAllocation.Offset, LOD.LeafBonePathBufferAllocation.Count);
			LOD.LeafBonePathBufferAllocation = {};
		}
	}

	for (FSequence* Sequence : ProxyUserData->Sequences)
	{
		check(Sequence && Sequence->RefCount > 0);
		--Sequence->RefCount;

		if (Sequence->RefCount == 0)
		{
			if (Sequence->BufferAllocation.IsValid())
			{
				SequenceTransformAllocator.Free(Sequence->BufferAllocation.Offset, Sequence->BufferAllocation.Count);
				Sequence->BufferAllocation = {};
			}

			SequencesToUpload.RemoveSingleSwap(Sequence, EAllowShrinking::No);
			SequenceRegistry.Remove(Sequence->RegistryKey);
			Sequence = nullptr;

			DEC_DWORD_STAT(STAT_AnimSequenceTransformProvider_Sequences);
		}
	}

	for (FMapping* Mapping : ProxyUserData->Mappings)
	{
		check(Mapping && Mapping->RefCount > 0);
		--Mapping->RefCount;

		if (Mapping->RefCount == 0)
		{
			if (Mapping->MappingTransformBufferAllocation.IsValid())
			{
				SequenceTransformAllocator.Free(Mapping->MappingTransformBufferAllocation.Offset, Mapping->MappingTransformBufferAllocation.Count);
				Mapping->MappingTransformBufferAllocation = {};
				Mapping->InvGlobalRefPoseTransformBufferOffset = 0;
			}

			if (Mapping->RetargetingDataBufferAllocation.IsValid())
			{
				RetargetingDataAllocator.Free(Mapping->RetargetingDataBufferAllocation.Offset, Mapping->RetargetingDataBufferAllocation.Count);
				Mapping->RetargetingDataBufferAllocation = {};
			}

			MappingsToUpload.RemoveSingleSwap(Mapping, EAllowShrinking::No);
			MappingRegistry.Remove(FMappingRegistryKey(Mapping->SourceSkeleton, Mapping->SkinnedAsset, Mapping->LODIndex));
			Mapping = nullptr;

			DEC_DWORD_STAT(STAT_AnimSequenceTransformProvider_Mappings);
		}
	}

	delete ProxyUserData;
}

template <typename T>
class TBufferUploadData
{
public:
	TBufferUploadData(T* InElements, int32 InMaxElements)
		: Elements(InElements)
		, MaxElements(InMaxElements)
	{}

	T& Add_GetRef()
	{
		check(NumElements < MaxElements);
		return Elements[NumElements++];
	}

private:
	T* Elements;
	int32 MaxElements;
	int32 NumElements = 0;
};

template <typename T>
FRDGBuffer* CreateByteAddressBuffer(FRDGBuilder& GraphBuilder, uint32 MaxNumElements, const TCHAR* Name)
{
	return GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(MaxNumElements * sizeof(T)), Name);
}

template <typename T>
TBufferUploadData<T> Lock(FRDGBuilder& GraphBuilder, FRDGBuffer* Buffer)
{
	GraphBuilder.ConvertToExternalBuffer(Buffer);

	return TBufferUploadData<T>(reinterpret_cast<T*>(GraphBuilder.RHICmdList.LockBuffer(Buffer->GetRHIUnchecked(), 0, Buffer->Desc.GetSize(), RLM_WriteOnly)), Buffer->Desc.GetSize() / sizeof(T));
}

void Unlock(FRDGBuilder& GraphBuilder, FRDGBuffer* Buffer)
{
	GraphBuilder.RHICmdList.UnlockBuffer(Buffer->GetRHIUnchecked());
}

void FAnimSequenceTransformProvider::ProvideGPUTransforms(FSkinningTransformProvider::FProviderContext& Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAnimSequenceTransformProvider::ProvideGPUTransforms);
	FRDGBuilder& GraphBuilder = Context.GraphBuilder;
	static const uint32 BonesPerGroup = FEvaluateAnimSequenceCS::BonesPerGroup;

	SequenceTransformAllocator.Consolidate();
	RetargetingDataAllocator.Consolidate();
	LeafBonePathAllocator.Consolidate();

	uint32 MaxTotalSubTracks = 0;

	for (const FSkinningTransformProvider::FProviderIndirection Indirection : Context.Indirections)
	{
		FInstancedSkinningSceneExtensionProxy* ExtensionProxy = static_cast<FInstancedSkinningSceneExtensionProxy*>(Context.Proxies[Indirection.Index]);
		FProxyUserData& ProxyUserData = static_cast<FProxyUserData&>(ExtensionProxy->GetUserDataChecked());
		MaxTotalSubTracks += 2 * ProxyUserData.Tracks.GetNumActiveTracks();
	}

	if (!MaxTotalSubTracks)
	{
		return;
	}

	struct FTrackUpdateRequest
	{
		uint8 bNeedsCurrent : 1;
		uint8 UpdateMode    : 7;

		void SetUpdateMode(EPreviousBoneTransformUpdateMode InUpdateMode)
		{
			UpdateMode = static_cast<uint8>(InUpdateMode);
		}

		EPreviousBoneTransformUpdateMode GetUpdateMode() const
		{
			return static_cast<EPreviousBoneTransformUpdateMode>(UpdateMode);
		}
	};

	TArray<FTrackUpdateRequest, SceneRenderingAllocator> TrackUpdateRequests;
	TrackUpdateRequests.Reserve(MaxTotalSubTracks);

	uint32 NumTotalIntermediateTransforms = 0;
	uint32 NumTotalEvaluateBlockHeaders = 0;
	uint32 NumTotalEvaluateBlendBlockHeaders = 0;
	uint32 NumTotalScatterBlockHeaders = 0;
	uint32 NumTotalConcatenateBlockHeaders = 0;

	for (const FSkinningTransformProvider::FProviderIndirection Indirection : Context.Indirections)
	{
		FInstancedSkinningSceneExtensionProxy* ExtensionProxy = static_cast<FInstancedSkinningSceneExtensionProxy*>(Context.Proxies[Indirection.Index]);
		FProxyUserData& ProxyUserData = static_cast<FProxyUserData&>(ExtensionProxy->GetUserDataChecked());
		const uint32 LODIndex = ExtensionProxy->GetLOD();
		const FProxyUserData::FLOD& LOD = ProxyUserData.LODs[LODIndex];
		FAnimSequenceTrackRenderPool& Tracks = ProxyUserData.Tracks;
		ProxyUserData.TrackHistories.SetNum(Tracks.GetNumTracks());

		const uint32 NumEvaluateBlockHeaders    = FMath::DivideAndRoundUp(LOD.BoneTables.NumCompactBones, BonesPerGroup);
		const uint32 NumScatterBlockHeaders     = FMath::DivideAndRoundUp(LOD.BoneTables.NumTransforms, BonesPerGroup);
		const uint32 NumConcatenateBlockHeaders = FMath::DivideAndRoundUp(LOD.LeafBonePathData.NumLeafBones, BonesPerGroup);
		const uint32 CurrentTransformSlot = Indirection.CurrentTransformOffset < Indirection.PreviousTransformOffset ? 0 : 1;
	
		int32 NumSubTracks = 0;
		int32 NumEvaluateSubTracks = 0;
		int32 NumEvaluateBlendSubTracks = 0;

		Tracks.EnumerateActiveTracks([&] (int32 TrackIndex)
		{
			const FAnimSequenceTrackRenderData& Data   = Tracks.GetData(TrackIndex);
			const FAnimSequenceTrackPackedData& Source = Data.GetSource();
			const FAnimSequenceTrackPackedData& Target = Data.GetTarget();
			const float SourcePosition                 = Source.GetPosition();
			const float SourcePreviousPosition         = Source.GetPreviousPosition();
			const float TargetPosition                 = Target.GetPosition();
			const float TargetPreviousPosition         = Target.GetPreviousPosition();
			const float BlendWeight                    = Data.GetBlendWeight();

			// Dirty previous transforms means the whole allocation is dirty. Rebuild everything.
			const bool bForceUpdateAll = EnumHasAnyFlags(Indirection.DirtyBoneTransforms, EDirtyBoneTransforms::Previous);
			FTrackHistory::FUpdateResult UpdateResult = ProxyUserData.TrackHistories[TrackIndex].Update(Data, CurrentTransformSlot, bForceUpdateAll);

			FTrackUpdateRequest UpdateRequest;
			UpdateRequest.SetUpdateMode(EPreviousBoneTransformUpdateMode::None);
			UpdateRequest.bNeedsCurrent = UpdateResult.bNeedsCurrent;

			if (UpdateResult.bNeedsPrevious)
			{
				UpdateRequest.UpdateMode = uint8(UpdateResult.bNeedsCurrent && UpdateResult.bNeedsPrevious && TargetPosition == TargetPreviousPosition && SourcePosition == SourcePreviousPosition
					? EPreviousBoneTransformUpdateMode::DuplicateCurrentToPrevious
					: EPreviousBoneTransformUpdateMode::UpdatePrevious);
			}

			const int32 NumLocalSubTracks = UpdateResult.bNeedsCurrent + (UpdateRequest.GetUpdateMode() == EPreviousBoneTransformUpdateMode::UpdatePrevious ? 1 : 0);

			NumSubTracks              += NumLocalSubTracks;
			NumEvaluateSubTracks      += BlendWeight <= 0.0f ? NumLocalSubTracks : 0;
			NumEvaluateBlendSubTracks += BlendWeight >  0.0f ? NumLocalSubTracks : 0;

			TrackUpdateRequests.Emplace(UpdateRequest);
		});

		NumTotalIntermediateTransforms    += NumSubTracks * LOD.BoneTables.NumCompactBones;
		NumTotalEvaluateBlockHeaders      += NumEvaluateSubTracks * NumEvaluateBlockHeaders;
		NumTotalEvaluateBlendBlockHeaders += NumEvaluateBlendSubTracks * NumEvaluateBlockHeaders;
		NumTotalScatterBlockHeaders       += NumSubTracks * NumScatterBlockHeaders;
		NumTotalConcatenateBlockHeaders   += NumSubTracks * NumConcatenateBlockHeaders;
	}

	uint32 NumTotalSequenceTransforms = 0;
	uint32 NumTotalRetargetingDatas = 0;
	uint32 NumTotalLeafBonePathElements = 0;

	for (FMapping* Mapping : MappingsToUpload)
	{
		const int32 NumInvGlobalRefPoses     = Mapping->NumCompactBones;
		const int32 NumRetargetingTransforms = (Mapping->RetargetingTables.bRequiresRefPoseRetarget ? 2 : 1);
		const int32 NumTransforms            = Mapping->NumCompactBones * NumRetargetingTransforms + NumInvGlobalRefPoses;
		const int32 NumRetargetingDatas      = Mapping->NumCompactBones;

		Mapping->MappingTransformBufferAllocation.Count  = NumTransforms;
		Mapping->MappingTransformBufferAllocation.Offset = SequenceTransformAllocator.Allocate(NumTransforms);

		Mapping->InvGlobalRefPoseTransformBufferOffset = Mapping->MappingTransformBufferAllocation.Offset;
		Mapping->RetargetingTransformBufferOffset      = Mapping->MappingTransformBufferAllocation.Offset + NumInvGlobalRefPoses;

		Mapping->RetargetingDataBufferAllocation.Count = NumRetargetingDatas;
		Mapping->RetargetingDataBufferAllocation.Offset = RetargetingDataAllocator.Allocate(NumRetargetingDatas);

		NumTotalSequenceTransforms += NumTransforms;
		NumTotalRetargetingDatas  += NumRetargetingDatas;
	}

	if (!MappingsToUpload.IsEmpty())
	{
		GraphBuilder.AddPostExecuteCallback([this]
		{
			MappingsToUpload.Empty();
		});
	}

	for (FSequence* Sequence : SequencesToUpload)
	{
		const int32 NumTransforms = Sequence->NumAnimBones * Sequence->NumFrames;

		if (!Sequence->BufferAllocation.IsValid())
		{
			Sequence->BufferAllocation.Count  = NumTransforms;
			Sequence->BufferAllocation.Offset = SequenceTransformAllocator.Allocate(NumTransforms);
		}

		NumTotalSequenceTransforms += NumTransforms;
	}

	for (FProxyUserData* ProxyUserData : ProxyUserDatasToUpload)
	{
		for (FProxyUserData::FLOD& LOD : ProxyUserData->LODs)
		{
			if (LOD.IsValid())
			{
				const int32 NumLeafBonePaths = LOD.LeafBonePathData.Buffer.Num();
				const int32 NumElements = NumLeafBonePaths + LOD.BoneTables.NumTransforms;

				LOD.LeafBonePathBufferAllocation.Count = NumElements;
				LOD.LeafBonePathBufferAllocation.Offset = LeafBonePathAllocator.Allocate(NumElements);

				LOD.BoneMapBufferOffset = LOD.LeafBonePathBufferAllocation.Offset + NumLeafBonePaths;

				NumTotalLeafBonePathElements += NumElements;
			}
		}
	}

	int32& NumTotalFramesRequested = *GraphBuilder.AllocPOD<int32>();
	NumTotalFramesRequested = 0;

	FRDGBuffer* EvaluateBlockHeaderBuffer      = CreateByteAddressBuffer<UE::HLSL::FEvaluateAnimSequenceBlockHeader>(GraphBuilder, NumTotalEvaluateBlockHeaders, TEXT("AnimSequenceTransformProvider.EvaluateBlockHeaders"));
	FRDGBuffer* EvaluateBlendBlockHeaderBuffer = CreateByteAddressBuffer<UE::HLSL::FEvaluateAnimSequenceBlendBlockHeader>(GraphBuilder, NumTotalEvaluateBlendBlockHeaders, TEXT("AnimSequenceTransformProvider.EvaluateBlendBlockHeaders"));
	FRDGBuffer* ScatterBlockHeaderBuffer       = CreateByteAddressBuffer<UE::HLSL::FScatterTransformsBlockHeader>(GraphBuilder, NumTotalScatterBlockHeaders, TEXT("AnimSequenceTransformProvider.ScatterBlockHeaders"));
	FRDGBuffer* ConcatenateBlockHeaderBuffer   = CreateByteAddressBuffer<UE::HLSL::FConcatenateBlockHeader>(GraphBuilder, NumTotalConcatenateBlockHeaders, TEXT("AnimSequenceTransformProvider.ConcatenateBlockHeaders"));

	TBufferUploadData<UE::HLSL::FEvaluateAnimSequenceBlockHeader> EvaluateBlockHeaders           = Lock<UE::HLSL::FEvaluateAnimSequenceBlockHeader>(GraphBuilder, EvaluateBlockHeaderBuffer);
	TBufferUploadData<UE::HLSL::FEvaluateAnimSequenceBlendBlockHeader> EvaluateBlendBlockHeaders = Lock<UE::HLSL::FEvaluateAnimSequenceBlendBlockHeader>(GraphBuilder, EvaluateBlendBlockHeaderBuffer);
	TBufferUploadData<UE::HLSL::FScatterTransformsBlockHeader> ScatterBlockHeaders               = Lock<UE::HLSL::FScatterTransformsBlockHeader>(GraphBuilder, ScatterBlockHeaderBuffer);
	TBufferUploadData<UE::HLSL::FConcatenateBlockHeader> ConcatenateBlockHeaders                 = Lock<UE::HLSL::FConcatenateBlockHeader>(GraphBuilder, ConcatenateBlockHeaderBuffer);

	UE::Tasks::FTask ProcessTask = GraphBuilder.AddSetupTask(
		[
			  this
			, &ViewFamily = Context.ViewFamily
			, Indirections = Context.Indirections
			, Proxies = Context.Proxies
			, &NumTotalFramesRequested
			, TrackUpdateRequests = MoveTemp(TrackUpdateRequests)
			, EvaluateBlockHeaders
			, EvaluateBlendBlockHeaders
			, ScatterBlockHeaders
			, ConcatenateBlockHeaders
		] () mutable
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FAnimSequenceTransformProvider::EvaluateAnimSequences);

		uint32 IntermediateTransformOffset = 0;
		uint32 NumActiveTracks = 0;
		uint32 NumEvaluateBlocks = 0;
		uint32 NumEvaluateBlendBlocks = 0;
		uint32 NumCurrentTransformUpdates = 0;
		uint32 NumPreviousTransformUpdates = 0;

		const auto EvaluateAnimSequence = [&](
			const FSkinningTransformProvider::FProviderIndirection& Indirection,
			const FProxyUserData::FLOD& LOD,
			const FMapping& SourceMapping,
			const FMapping& TargetMapping,
			FSequence& SourceSequence,
			FSequence& TargetSequence,
			float SourceTime,
			float TargetTime,
			float BlendWeight,
			uint32 MaxBoneTransformCount,
			uint32 DstTransformBufferOffset1,
			uint32 DstTransformBufferOffset2)
		{
			const auto GetBlockTransformCount = [](uint32 BlockIndex, uint32 TotalCount, uint32 BlockSize) -> uint32
			{
				return FMath::Min(BlockSize, TotalCount - BlockIndex * BlockSize);
			};

			int32 SourceKeyIndex0, SourceKeyIndex1;
			float SourceAlpha;
			SourceSequence.GetKeyIndicesFromTime(SourceKeyIndex0, SourceKeyIndex1, SourceAlpha, SourceTime);

			NumTotalFramesRequested += SourceSequence.RequestFrame(SourceKeyIndex0);
			NumTotalFramesRequested += SourceSequence.RequestFrame(SourceKeyIndex1);

			// Evaluation Pass
			{
				check(SourceMapping.NumCompactBones == TargetMapping.NumCompactBones);
				const uint32 NumBlocks = FMath::DivideAndRoundUp(TargetMapping.NumCompactBones, BonesPerGroup);

				const uint32 SourceSequenceTransformBufferOffset    = SourceSequence.BufferAllocation.Offset * sizeof(FBoneTransformWithScale);
				const uint32 SourceRetargetingTransformBufferOffset = SourceMapping.RetargetingTransformBufferOffset * sizeof(FBoneTransformWithScale);
				const uint32 SourceRetargetingDataBufferOffset      = SourceMapping.RetargetingDataBufferAllocation.Offset * sizeof(UE::HLSL::FBoneRetargetingData);

				if (BlendWeight > 0.0f)
				{
					int32 TargetKeyIndex0, TargetKeyIndex1;
					float TargetAlpha;
					TargetSequence.GetKeyIndicesFromTime(TargetKeyIndex0, TargetKeyIndex1, TargetAlpha, TargetTime);

					NumTotalFramesRequested += TargetSequence.RequestFrame(TargetKeyIndex0);
					NumTotalFramesRequested += TargetSequence.RequestFrame(TargetKeyIndex1);

					const uint32 TargetSequenceTransformBufferOffset    = TargetSequence.BufferAllocation.Offset * sizeof(FBoneTransformWithScale);
					const uint32 TargetRetargetingTransformBufferOffset = TargetMapping.RetargetingTransformBufferOffset * sizeof(FBoneTransformWithScale);
					const uint32 TargetRetargetingDataBufferOffset      = TargetMapping.RetargetingDataBufferAllocation.Offset * sizeof(UE::HLSL::FBoneRetargetingData);

					for (uint32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
					{
						UE::HLSL::FEvaluateAnimSequenceBlendBlockHeader& BlockHeader = EvaluateBlendBlockHeaders.Add_GetRef();

						BlockHeader.SourceAlpha                            = SourceAlpha;
						BlockHeader.TargetAlpha                            = TargetAlpha;
						BlockHeader.BlendWeight                            = BlendWeight;
						BlockHeader.SourceKeyIndex0                        = SourceKeyIndex0;
						BlockHeader.SourceKeyIndex1                        = SourceKeyIndex1;
						BlockHeader.TargetKeyIndex0                        = TargetKeyIndex0;
						BlockHeader.TargetKeyIndex1                        = TargetKeyIndex1;
						BlockHeader.SourceSequenceTransformBufferOffset    = SourceSequenceTransformBufferOffset;
						BlockHeader.TargetSequenceTransformBufferOffset    = TargetSequenceTransformBufferOffset;
						BlockHeader.TargetRetargetingTransformBufferOffset = TargetRetargetingTransformBufferOffset;
						BlockHeader.SourceRetargetingTransformBufferOffset = SourceRetargetingTransformBufferOffset;
						BlockHeader.TargetRetargetingDataBufferOffset      = TargetRetargetingDataBufferOffset;
						BlockHeader.SourceRetargetingDataBufferOffset      = SourceRetargetingDataBufferOffset;
						BlockHeader.SourceNumAnimBones                     = SourceSequence.NumAnimBones;
						BlockHeader.TargetNumAnimBones                     = TargetSequence.NumAnimBones;
						BlockHeader.DstTransformBufferOffset               = IntermediateTransformOffset;
						BlockHeader.BlockLocalIndex                        = BlockIndex;
						BlockHeader.BlockTransformCount                    = GetBlockTransformCount(BlockIndex, TargetMapping.NumCompactBones, BonesPerGroup);
					}

					NumEvaluateBlendBlocks += NumBlocks;
				}
				else
				{
					for (uint32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
					{
						UE::HLSL::FEvaluateAnimSequenceBlockHeader& BlockHeader = EvaluateBlockHeaders.Add_GetRef();

						BlockHeader.SequenceTransformBufferOffset    = SourceSequenceTransformBufferOffset;
						BlockHeader.RetargetingTransformBufferOffset = SourceRetargetingTransformBufferOffset;
						BlockHeader.RetargetingDataBufferOffset      = SourceRetargetingDataBufferOffset;
						BlockHeader.DstTransformBufferOffset         = IntermediateTransformOffset;
						BlockHeader.NumAnimBones                     = SourceSequence.NumAnimBones;
						BlockHeader.KeyIndex0                        = SourceKeyIndex0;
						BlockHeader.KeyIndex1                        = SourceKeyIndex1;
						BlockHeader.Alpha                            = SourceAlpha;
						BlockHeader.BlockLocalIndex                  = BlockIndex;
						BlockHeader.BlockTransformCount              = GetBlockTransformCount(BlockIndex, TargetMapping.NumCompactBones, BonesPerGroup);
					}

					NumEvaluateBlocks += NumBlocks;
				}
			}

			// Concatenate Local to Global Pass
			{
				const uint32 NumLeafBones = LOD.LeafBonePathData.NumLeafBones;
				const uint32 NumBlocks    = FMath::DivideAndRoundUp(NumLeafBones, BonesPerGroup);

				const uint32 LeafBonePathBufferOffset = LOD.LeafBonePathBufferAllocation.Offset * sizeof(uint32);

				for (uint32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
				{
					UE::HLSL::FConcatenateBlockHeader& BlockHeader = ConcatenateBlockHeaders.Add_GetRef();

					BlockHeader.LeafBonePathBufferOffset = LeafBonePathBufferOffset;
					BlockHeader.TransformBufferOffset    = IntermediateTransformOffset;
					BlockHeader.NumPrefetchBones         = FMath::Min(LOD.BoneTables.NumCompactBones, BonesPerGroup);
					BlockHeader.BlockLocalIndex          = BlockIndex;
					BlockHeader.BlockLeafBoneCount       = GetBlockTransformCount(BlockIndex, NumLeafBones, BonesPerGroup);
				}
			}

			// Scatter Pass
			{
				const uint32 NumBlocks           = FMath::DivideAndRoundUp(MaxBoneTransformCount, BonesPerGroup);
				const uint32 BoneMapBufferOffset = LOD.BoneMapBufferOffset * sizeof(uint32);

				const uint32 InvGlobalRefPoseTransformBufferOffset = SourceMapping.InvGlobalRefPoseTransformBufferOffset * sizeof(FBoneTransformWithScale);

				for (uint32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
				{
					UE::HLSL::FScatterTransformsBlockHeader& BlockHeader = ScatterBlockHeaders.Add_GetRef();

					BlockHeader.InvGlobalRefPoseTransformBufferOffset = InvGlobalRefPoseTransformBufferOffset;
					BlockHeader.SrcTransformBufferOffset              = IntermediateTransformOffset;
					BlockHeader.DstTransformBufferOffset1             = DstTransformBufferOffset1;
					BlockHeader.DstTransformBufferOffset2             = DstTransformBufferOffset2;
					BlockHeader.BoneMapOffset                         = BoneMapBufferOffset;
					BlockHeader.BlockLocalIndex                       = BlockIndex;
					BlockHeader.BlockTransformCount                   = GetBlockTransformCount(BlockIndex, MaxBoneTransformCount, BonesPerGroup);
				}
			}

			IntermediateTransformOffset += SourceMapping.NumCompactBones * sizeof(FBoneTransformWithScale);
		};

		const float GlobalTimeScale = CVarAnimSequenceTransformProviderTimeScale.GetValueOnRenderThread();
		const float DeltaTime = ViewFamily.Time.GetDeltaWorldTimeSeconds() * GlobalTimeScale;
		uint32 UpdateResultIndex = 0;

		for (const FSkinningTransformProvider::FProviderIndirection Indirection : Indirections)
		{
			FInstancedSkinningSceneExtensionProxy* ExtensionProxy = static_cast<FInstancedSkinningSceneExtensionProxy*>(Proxies[Indirection.Index]);
			const uint32 LODIndex = ExtensionProxy->GetLOD();

			FProxyUserData& ProxyUserData = static_cast<FProxyUserData&>(ExtensionProxy->GetUserDataChecked());
			FProxyUserData::FLOD& LOD = ProxyUserData.LODs[LODIndex];
			FAnimSequenceTrackRenderPool& Tracks = ProxyUserData.Tracks;

			const uint32 CurrentTransformOffset  = Indirection.CurrentTransformOffset;
			const uint32 PreviousTransformOffset = Indirection.PreviousTransformOffset;

			Tracks.EnumerateActiveTracks([&] (int32 TrackIndex)
			{
				FAnimSequenceTrackRenderData& Data = Tracks.GetData(TrackIndex);

				const FAnimSequenceTrackPackedData& Source = Data.GetSource();
				const FAnimSequenceTrackPackedData& Target = Data.GetTarget();

				const FMapping& SourceMapping = ProxyUserData.GetMapping(Source, LODIndex);
				const FMapping& TargetMapping = ProxyUserData.GetMapping(Target, LODIndex);
				FSequence& SourceSequence = ProxyUserData.GetSequence(Source);
				FSequence& TargetSequence = ProxyUserData.GetSequence(Target);

				const FTrackUpdateRequest UpdateRequest = TrackUpdateRequests[UpdateResultIndex++];
	
				const float SourcePosition         = Source.GetPosition();
				const float SourcePreviousPosition = Source.GetPreviousPosition();
				const float TargetPosition         = Target.GetPosition();
				const float TargetPreviousPosition = Target.GetPreviousPosition();
				const float BlendWeight            = Data.GetBlendWeight();

				const uint32 TrackTransformOffset         = TrackIndex * LOD.BoneTables.NumTransforms * 2 * sizeof(FCompressedBoneTransform);
				const uint32 TrackCurrentTransformOffset  = TrackTransformOffset + CurrentTransformOffset;
				const uint32 TrackPreviousTransformOffset = TrackTransformOffset + PreviousTransformOffset;

				if (UpdateRequest.bNeedsCurrent)
				{
					uint32 OutputTransformOffset1 = TrackCurrentTransformOffset;
					uint32 OutputTransformOffset2 = UpdateRequest.GetUpdateMode() == EPreviousBoneTransformUpdateMode::DuplicateCurrentToPrevious ? TrackPreviousTransformOffset : TrackCurrentTransformOffset;

					EvaluateAnimSequence(
						Indirection,
						LOD,
						SourceMapping, TargetMapping,
						SourceSequence, TargetSequence,
						SourcePosition, TargetPosition,
						BlendWeight,
						LOD.BoneTables.NumTransforms,
						OutputTransformOffset1, OutputTransformOffset2);

					NumCurrentTransformUpdates++;
				}

				if (UpdateRequest.GetUpdateMode() == EPreviousBoneTransformUpdateMode::UpdatePrevious)
				{
					EvaluateAnimSequence(
						Indirection,
						LOD,
						SourceMapping, TargetMapping,
						SourceSequence, TargetSequence,
						SourcePreviousPosition, TargetPreviousPosition,
						BlendWeight,
						LOD.BoneTables.NumTransforms,
						TrackPreviousTransformOffset, TrackPreviousTransformOffset);

					NumPreviousTransformUpdates++;
				}

				Data.Tick(SourceSequence.PlayLength, TargetSequence.PlayLength, DeltaTime);
				NumActiveTracks++;
			});
		}

		INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_ActiveTracks, NumActiveTracks);
		INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_EvaluateBlocks, NumEvaluateBlocks);
		INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_EvaluateBlendBlocks, NumEvaluateBlendBlocks);
		INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_CurrentTransformUpdates, NumCurrentTransformUpdates);
		INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_PreviousTransformUpdates, NumPreviousTransformUpdates);
	});

	Unlock(GraphBuilder, EvaluateBlockHeaderBuffer);
	Unlock(GraphBuilder, EvaluateBlendBlockHeaderBuffer);
	Unlock(GraphBuilder, ScatterBlockHeaderBuffer);
	Unlock(GraphBuilder, ConcatenateBlockHeaderBuffer);

	FRDGBuffer* SequenceTransformBuffer = SequenceTransformPersistentBuffer.ResizeBufferIfNeeded(GraphBuilder, SequenceTransformAllocator.GetMaxSize());
	FRDGBuffer* RetargetingDataBuffer = RetargetingDataPersistentBuffer.ResizeBufferIfNeeded(GraphBuilder, RetargetingDataAllocator.GetMaxSize());
	FRDGBuffer* LeafBonePathBuffer = LeafBonePathPersistentBuffer.ResizeBufferIfNeeded(GraphBuilder, LeafBonePathAllocator.GetMaxSize());

	SET_MEMORY_STAT(STAT_AnimSequenceTransformProvider_SequenceTransformMemory, SequenceTransformBuffer->Desc.GetSize());
	SET_MEMORY_STAT(STAT_AnimSequenceTransformProvider_RetargetingDataMemory, RetargetingDataBuffer->Desc.GetSize());
	SET_MEMORY_STAT(STAT_AnimSequenceTransformProvider_LeafBonePathMemory, LeafBonePathBuffer->Desc.GetSize());

	bool bExecuteScatterUpload = false;

	if (NumTotalSequenceTransforms > 0)
	{
		Context.ScatterUploadBuilder.AddPrerequisiteTask(ProcessTask);

		Context.ScatterUploadBuilder.AddPass(GraphBuilder, SequenceTransformUploadBuffer, SequenceTransformBuffer, NumTotalSequenceTransforms, sizeof(FBoneTransformWithScale), TEXT("AnimSequenceTransformProvider.Sequences"),
			[this, &NumTotalFramesRequested] (FRDGScatterUploader& ScatterUploader)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FAnimSequenceTransformProvider::UploadSequences);

			for (const FMapping* Mapping : MappingsToUpload)
			{
				TArrayView<FBoneTransformWithScale> DstTransforms = ScatterUploader.Add_GetRef<FBoneTransformWithScale>(Mapping->MappingTransformBufferAllocation.Offset, Mapping->MappingTransformBufferAllocation.Count);

				for (uint32 CompactBoneIndex = 0; CompactBoneIndex < Mapping->NumCompactBones; ++CompactBoneIndex)
				{
					DstTransforms[CompactBoneIndex].SetTransform(Mapping->InvGlobalRefPoseTransforms[CompactBoneIndex]);

					const uint32 RetargetTransformIndex = Mapping->NumCompactBones + CompactBoneIndex * (Mapping->RetargetingTables.bRequiresRefPoseRetarget ? 2 : 1);
					DstTransforms[RetargetTransformIndex].SetTransform(Mapping->RetargetingTables.Transform[CompactBoneIndex]);

					if (Mapping->RetargetingTables.bRequiresRefPoseRetarget)
					{
						FBoneTransformWithScale& RefPoseSlot = DstTransforms[RetargetTransformIndex + 1];
						const FQuat4f& Q0 = Mapping->RetargetingTables.RefPoseRetargetQuats[CompactBoneIndex].Get<0>();
						const FQuat4f& Q1 = Mapping->RetargetingTables.RefPoseRetargetQuats[CompactBoneIndex].Get<1>();

						// Pack Q0 into Rotation
						RefPoseSlot.Rotation[0] = Q0.X;
						RefPoseSlot.Rotation[1] = Q0.Y;
						RefPoseSlot.Rotation[2] = Q0.Z;
						RefPoseSlot.Rotation[3] = Q0.W;

						// Pack Q1 into Translation + Scale
						RefPoseSlot.Translation[0] = Q1.X;
						RefPoseSlot.Translation[1] = Q1.Y;
						RefPoseSlot.Translation[2] = Q1.Z;
						RefPoseSlot.Scale          = Q1.W;
					}
				}
			}

			BoneTrackArray TrackToBoneIndexMap;
			FMemMark Mark(FMemStack::Get());
			TArray<FTransform, TMemStackAllocator<>> AnimLocalPoses;
			uint32 NumSequenceFrameUploads = 0;
			int32 SequenceIndex = 0;

			const int32 UploadBudget = FMath::Max<int32>(0, CVarAnimSequenceTransformProviderUploadBudget.GetValueOnRenderThread() - NumTotalFramesRequested);
			const int32 UploadBudgetDivisor = FMath::Max(1, SequencesToUpload.Num());
			const int32 FramesPerSequence = UploadBudget / UploadBudgetDivisor;
			int32 NumFramesLeftover       = UploadBudget % UploadBudgetDivisor;

			while (SequenceIndex < SequencesToUpload.Num())
			{
				FSequence& Sequence = *SequencesToUpload[SequenceIndex];

				int32 NumBudgetFramesToUpload = FramesPerSequence + (NumFramesLeftover > 0 ? 1 : 0);
				NumFramesLeftover = FMath::Max(NumFramesLeftover - 1, 0);

				while (Sequence.NextFrameToUpload < Sequence.NumFrames && NumBudgetFramesToUpload > 0)
				{
					const int32 FrameStep = 1u << Sequence.TargetSampleRateLevel;

					if (Sequence.FramesUploaded[Sequence.NextFrameToUpload] || Sequence.FramesRequested[Sequence.NextFrameToUpload])
					{
						Sequence.NextFrameToUpload += FrameStep;
						continue;
					}

					Sequence.FramesRequested[Sequence.NextFrameToUpload] = true;
					Sequence.NumFramesRequested++;
					Sequence.NextFrameToUpload += FrameStep;
					NumBudgetFramesToUpload--;
				}

				if (Sequence.NextFrameToUpload >= Sequence.NumFrames && Sequence.TargetSampleRateLevel > 0)
				{
					Sequence.TargetSampleRateLevel--;
					Sequence.CurrentSampleRateLevel--;
					Sequence.NextFrameToUpload = 1u << Sequence.TargetSampleRateLevel;
				}

				if (Sequence.NumFramesRequested > 0)
				{
					const UAnimSequence* AnimSequence = Sequence.Sequence;
					UAnimSequence::FScopedCompressedAnimSequence CompressedAnimSequence = AnimSequence->GetCompressedData();
					const FCompressedAnimSequence& PlatformCompressedData = CompressedAnimSequence.Get();

					const TArray<FTransform>& AnimRefLocalPoses = AnimSequence->GetSkeleton()->GetRefLocalPoses();
					check(Sequence.NumAnimBones == AnimRefLocalPoses.Num());

					const int32 NumTracks = PlatformCompressedData.CompressedTrackToSkeletonMapTable.Num();
					TrackToBoneIndexMap.Reset(NumTracks);

					for (int32 TrackIndex = 0; TrackIndex < NumTracks; ++TrackIndex)
					{
						const int32 BoneIndex = PlatformCompressedData.GetSkeletonIndexFromTrackIndex(TrackIndex);

						// We only care about raw bones.
						if (BoneIndex < (int32)Sequence.NumAnimBones)
						{
							TrackToBoneIndexMap.Add(BoneTrackPair(BoneIndex, TrackIndex));
						}
					}

					FAnimSequenceDecompressionContext DecompressionContext(
						  Sequence.SampleRate
						, Sequence.NumFrames
						, AnimSequence->Interpolation
						, AnimSequence->GetRetargetTransformsSourceName()
						, *PlatformCompressedData.CompressedDataStructure
						, AnimRefLocalPoses
						, PlatformCompressedData.CompressedTrackToSkeletonMapTable
						, AnimSequence->GetSkeleton()
						, AnimSequence->IsValidAdditive()
						, AnimSequence->GetAdditiveAnimType()
					);

					AnimLocalPoses.Reset(AnimRefLocalPoses.Num());
					AnimLocalPoses.Append(AnimRefLocalPoses);

					for (TConstSetBitIterator<> BitIt(Sequence.FramesRequested); BitIt; ++BitIt)
					{
						TRACE_CPUPROFILER_EVENT_SCOPE(FAnimSequenceTransformProvider::DecompressPose);
						const int32 FrameIndex = BitIt.GetIndex();

						const double SeekTime = Sequence.SampleRate.AsSeconds(FFrameTime(FrameIndex));
						DecompressionContext.Seek(SeekTime);

						if (PlatformCompressedData.BoneCompressionCodec)
						{
							TArrayView<FTransform> AnimLocalPosesView(AnimLocalPoses);
							PlatformCompressedData.BoneCompressionCodec->DecompressPose(DecompressionContext, TrackToBoneIndexMap, TrackToBoneIndexMap, TrackToBoneIndexMap, AnimLocalPosesView);
						}

						TArrayView<FBoneTransformWithScale> DstTransforms = ScatterUploader.Add_GetRef<FBoneTransformWithScale>(Sequence.BufferAllocation.Offset + Sequence.NumAnimBones * FrameIndex, Sequence.NumAnimBones);

						for (int32 BoneIndex = 0; BoneIndex < AnimLocalPoses.Num(); ++BoneIndex)
						{
							DstTransforms[BoneIndex].SetTransform(FTransform3f(AnimLocalPoses[BoneIndex]));
						}

						Sequence.NumFramesUploaded++;
						Sequence.FramesUploaded[FrameIndex] = true;
						Sequence.FramesRequested[FrameIndex] = false;
						NumSequenceFrameUploads++;
					}

					Sequence.NumFramesRequested = 0;
				}

				if (Sequence.NumFramesUploaded == Sequence.NumFrames)
				{
					SequencesToUpload.RemoveAtSwap(SequenceIndex, EAllowShrinking::No);
				}
				else
				{
					SequenceIndex++;
				}
			}

			INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_SequenceFrameUploads, NumSequenceFrameUploads);
		});

		bExecuteScatterUpload = true;
	}

	if (NumTotalRetargetingDatas > 0)
	{
		Context.ScatterUploadBuilder.AddPass(GraphBuilder, RetargetingDataUploadBuffer, RetargetingDataBuffer, NumTotalRetargetingDatas, sizeof(UE::HLSL::FBoneRetargetingData), TEXT("AnimSequenceTransformProvider.RetargetingData"),
			[this] (FRDGScatterUploader& ScatterUploader)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FAnimSequenceTransformProvider::UploadRetargetingData);

			for (const FMapping* Mapping : MappingsToUpload)
			{
				TArrayView<UE::HLSL::FBoneRetargetingData> DstRetargetingDatas = ScatterUploader.Add_GetRef<UE::HLSL::FBoneRetargetingData>(Mapping->RetargetingDataBufferAllocation.Offset, Mapping->RetargetingDataBufferAllocation.Count);

				for (uint32 CompactBoneIndex = 0; CompactBoneIndex < Mapping->NumCompactBones; ++CompactBoneIndex)
				{
					UE::HLSL::FBoneRetargetingData& RetargetingData = DstRetargetingDatas[CompactBoneIndex];
					RetargetingData.RetargetMode  = Mapping->RetargetingTables.Mode[CompactBoneIndex];
					RetargetingData.AnimBoneIndex = Mapping->RetargetingTables.CompactToAnim[CompactBoneIndex];
					RetargetingData.bRequiresRefPoseRetarget = Mapping->RetargetingTables.bRequiresRefPoseRetarget;
				}
			}
		});

		bExecuteScatterUpload = true;
	}

	if (NumTotalLeafBonePathElements > 0)
	{
		Context.ScatterUploadBuilder.AddPass(GraphBuilder, LeafBonePathUploadBuffer, LeafBonePathBuffer, NumTotalLeafBonePathElements, sizeof(uint32), TEXT("AnimSequenceTransformProvider.LeafBonePaths"),
			[this] (FRDGScatterUploader& ScatterUploader)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FAnimSequenceTransformProvider::UploadLeafBonePaths);

			for (const FProxyUserData* ProxyUserData : ProxyUserDatasToUpload)
			{
				const FSkinningSceneExtensionProxy& ExtensionProxy = ProxyUserData->SceneExtensionProxy;

				for (const FProxyUserData::FLOD& LOD : ProxyUserData->LODs)
				{
					if (!LOD.IsValid())
					{
						continue;
					}

					const FBoneTables& BoneTables = LOD.BoneTables;
					const FLeafBonePathData& LeafBonePathData = LOD.LeafBonePathData;

					TArrayView<uint32> DstBuffer = ScatterUploader.Add_GetRef<uint32>(LOD.LeafBonePathBufferAllocation.Offset, LOD.LeafBonePathBufferAllocation.Count);

					const int32 NumLeafBonePaths = LeafBonePathData.Buffer.Num();

					FMemory::Memcpy(DstBuffer.GetData(), LeafBonePathData.Buffer.GetData(), NumLeafBonePaths * sizeof(uint32));

					if (!BoneTables.TransformToMesh.IsEmpty())
					{
						for (int32 TransformIndex = 0; TransformIndex < BoneTables.TransformToMesh.Num(); ++TransformIndex)
						{
							const int32 MeshBoneIndex = BoneTables.TransformToMesh[TransformIndex];
							const int32 CompactBoneIndex = BoneTables.MeshToCompact[MeshBoneIndex];
							DstBuffer[NumLeafBonePaths + TransformIndex] = CompactBoneIndex;
						}
					}
					else
					{
						FMemory::Memcpy(DstBuffer.GetData() + NumLeafBonePaths, BoneTables.MeshToCompact.GetData(), BoneTables.MeshToCompact.Num() * sizeof(uint32));
					}
				}
			}
			ProxyUserDatasToUpload.Empty();
		});

		bExecuteScatterUpload = true;
	}

	if (bExecuteScatterUpload)
	{
		Context.ScatterUploadBuilder.Execute(Context.GraphBuilder);
	}

	FRDGBuffer* LocalSpaceTransformBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(NumTotalIntermediateTransforms * sizeof(FBoneTransformWithScale)), TEXT("AnimSequenceTransformProvider.LocalSpaceBoneTransforms"));
	FRDGBuffer* GlobalSpaceTransformBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(NumTotalIntermediateTransforms * sizeof(FBoneTransformWithScale)), TEXT("AnimSequenceTransformProvider.GlobalSpaceBoneTransforms"));

	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);

	RDG_EVENT_SCOPE_STAT(GraphBuilder, AnimSequenceTransformProvider, "AnimSequenceTransformProvider");

	// Dispatch 1.A: Evaluate animation sequences. Outputs animated local space bone transforms with retargeting.
	if (NumTotalEvaluateBlockHeaders > 0)
	{
		FEvaluateAnimSequenceCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FEvaluateAnimSequenceCS::FParameters>();
		PassParameters->RetargetingDataBuffer = GraphBuilder.CreateSRV(RetargetingDataBuffer);
		PassParameters->SequenceTransformBuffer = GraphBuilder.CreateSRV(SequenceTransformBuffer);
		PassParameters->EvaluateBlockHeaderBuffer = GraphBuilder.CreateSRV(EvaluateBlockHeaderBuffer);
		PassParameters->LocalSpaceTransformBufferUAV = GraphBuilder.CreateUAV(LocalSpaceTransformBuffer);

		TShaderMapRef<FEvaluateAnimSequenceCS> ComputeShader(ShaderMap);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("EvaluateAnimSequence"),
			ComputeShader,
			PassParameters,
			FIntVector(NumTotalEvaluateBlockHeaders, 1, 1)
		);
	}

	// Dispatch 1.B: Evaluate animation sequences for blends. Outputs animated local space bone transforms with retargeting.
	if (NumTotalEvaluateBlendBlockHeaders > 0)
	{
		FEvaluateAnimSequenceBlendCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FEvaluateAnimSequenceBlendCS::FParameters>();
		PassParameters->RetargetingDataBuffer = GraphBuilder.CreateSRV(RetargetingDataBuffer);
		PassParameters->SequenceTransformBuffer = GraphBuilder.CreateSRV(SequenceTransformBuffer);
		PassParameters->EvaluateBlockHeaderBuffer = GraphBuilder.CreateSRV(EvaluateBlendBlockHeaderBuffer);
		PassParameters->LocalSpaceTransformBufferUAV = GraphBuilder.CreateUAV(LocalSpaceTransformBuffer);

		TShaderMapRef<FEvaluateAnimSequenceBlendCS> ComputeShader(ShaderMap);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("EvaluateAnimSequenceBlend"),
			ComputeShader,
			PassParameters,
			FIntVector(NumTotalEvaluateBlendBlockHeaders, 1, 1)
		);
	}

	// Dispatch 2: Concatenate leaf bone transforms (local to global). Outputs global space bone transforms.
	{
		FConcatenateLocalToGlobalCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FConcatenateLocalToGlobalCS::FParameters>();
		PassParameters->LocalSpaceTransformBuffer = GraphBuilder.CreateSRV(LocalSpaceTransformBuffer);
		PassParameters->ConcatenateBlockHeaderBuffer = GraphBuilder.CreateSRV(ConcatenateBlockHeaderBuffer);
		PassParameters->LeafBonePathBuffer = GraphBuilder.CreateSRV(LeafBonePathBuffer);
		PassParameters->GlobalSpaceTransformBufferUAV = GraphBuilder.CreateUAV(GlobalSpaceTransformBuffer);

		TShaderMapRef<FConcatenateLocalToGlobalCS> ComputeShader(ShaderMap);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("ConcatenateLeafBoneTransforms"),
			ComputeShader,
			PassParameters,
			FIntVector(NumTotalConcatenateBlockHeaders, 1, 1)
		);
	}

	// Dispatch 3: Scatter transforms to final skinning scene buffer.
	{
		FScatterTransformsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FScatterTransformsCS::FParameters>();
		PassParameters->GlobalSpaceTransformBuffer = GraphBuilder.CreateSRV(GlobalSpaceTransformBuffer);
		PassParameters->SequenceTransformBuffer = GraphBuilder.CreateSRV(SequenceTransformBuffer);
		PassParameters->ScatterBlockHeaderBuffer = GraphBuilder.CreateSRV(ScatterBlockHeaderBuffer);
		PassParameters->BoneMapBuffer = GraphBuilder.CreateSRV(LeafBonePathBuffer);
		PassParameters->SkinningTransformBufferUAV = GetCompressedBoneTransformUAV(GraphBuilder, Context.TransformBuffer);

		TShaderMapRef<FScatterTransformsCS> ComputeShader(ShaderMap);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("ScatterTransforms"),
			ComputeShader,
			PassParameters,
			FIntVector(NumTotalScatterBlockHeaders, 1, 1)
		);
	}
}

void FAnimSequenceTransformProvider::ProvideCPUTransforms(FSkinningTransformProvider::FProviderContext& Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAnimSequenceTransformProvider::ProvideCPUTransforms);
	FRDGBuilder& GraphBuilder = Context.GraphBuilder;

	uint32 GlobalTransformCount = 0;

	for (const FSkinningTransformProvider::FProviderIndirection Indirection : Context.Indirections)
	{
		const FInstancedSkinningSceneExtensionProxy* ExtensionProxy = static_cast<FInstancedSkinningSceneExtensionProxy*>(Context.Proxies[Indirection.Index]);
		FAnimSequenceTransformProviderProxy* TransformProviderProxy = static_cast<FAnimSequenceTransformProviderProxy*>(ExtensionProxy->GetTransformProviderProxy());

		const uint32 TransformCount = ExtensionProxy->GetMaxBoneTransformCount();
		const uint32 ActiveAnimationCount = TransformProviderProxy->GetTracks().GetNumActiveTracks();
		GlobalTransformCount += ActiveAnimationCount * TransformCount * 2; // Current and Previous
	}

	if (GlobalTransformCount == 0)
	{
		return;
	}

	Context.ScatterUploadBuilder.AddPass(GraphBuilder, SkinningTransformUploadBuffer, Context.TransformBuffer, GlobalTransformCount, sizeof(FCompressedBoneTransform), TEXT("Skinning.AnimTransforms"),
		[this, Indirections = Context.Indirections, Proxies = Context.Proxies, &ViewFamily = Context.ViewFamily, GlobalTransformCount] (FRDGScatterUploader& ScatterUploader)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FAnimSequenceTransformProvider::ProvideCPUTransformsTask);

		BoneTrackArray TrackToBoneIndexMap;
		TArray<FTransform, SceneRenderingAllocator> SampledLocalAnimPose;
		TBitArray<SceneRenderingBitArrayAllocator> SampledLocalAnimPoseBits;

		const auto DecompressPose = [&TrackToBoneIndexMap, &SampledLocalAnimPose, &SampledLocalAnimPoseBits] (
			  const FBoneTables& BoneTables
			, const FMapping& Mapping
			, const FSequence& Sequence
			, float TimeOffset
			, TArray<FTransform3f, SceneRenderingAllocator>& SampledGlobalMeshPose
		)
		{
			const UAnimSequence* AnimSequence = Sequence.Sequence;
			UAnimSequence::FScopedCompressedAnimSequence CompressedAnimSequence = AnimSequence->GetCompressedData();
			const FCompressedAnimSequence& PlatformCompressedData = CompressedAnimSequence.Get();

			FAnimSequenceDecompressionContext DecompressionContext(
				  Sequence.SampleRate
				, Sequence.NumFrames
				, AnimSequence->Interpolation
				, AnimSequence->GetRetargetTransformsSourceName()
				, *PlatformCompressedData.CompressedDataStructure
				, AnimSequence->GetSkeleton()->GetRefLocalPoses()
				, PlatformCompressedData.CompressedTrackToSkeletonMapTable
				, AnimSequence->GetSkeleton()
				, AnimSequence->IsValidAdditive()
				, AnimSequence->GetAdditiveAnimType()
			);

			const uint32 NumCompressedTracks = PlatformCompressedData.CompressedTrackToSkeletonMapTable.Num();
			TrackToBoneIndexMap.Reset(NumCompressedTracks);
			
			TConstArrayView<FTransform> AnimRefLocalPoses = DecompressionContext.GetRefLocalPoses();
			SampledLocalAnimPose.SetNumUninitialized(BoneTables.NumCompactBones);
			SampledLocalAnimPoseBits.Init(false, BoneTables.NumCompactBones);

			for (uint32 CompressedTrackIndex = 0; CompressedTrackIndex < NumCompressedTracks; ++CompressedTrackIndex)
			{
				const int32 AnimBoneIndex = PlatformCompressedData.GetSkeletonIndexFromTrackIndex(CompressedTrackIndex);

				// We only care about raw bones.
				if (AnimBoneIndex < (int32)Sequence.NumAnimBones)
				{
					const int32 CompactBoneIndex = Mapping.RetargetingTables.AnimToCompact[AnimBoneIndex];

					if (CompactBoneIndex != INDEX_NONE)
					{
						TrackToBoneIndexMap.Add(BoneTrackPair(CompactBoneIndex, CompressedTrackIndex));
						SampledLocalAnimPose[CompactBoneIndex] = AnimRefLocalPoses[AnimBoneIndex];
						SampledLocalAnimPoseBits[CompactBoneIndex] = true;
					}
				}
			}

			DecompressionContext.Seek((double)TimeOffset);

			if (PlatformCompressedData.BoneCompressionCodec)
			{
				TArrayView<FTransform> SampledLocalAnimPoseView(SampledLocalAnimPose);
				PlatformCompressedData.BoneCompressionCodec->DecompressPose(DecompressionContext, TrackToBoneIndexMap, TrackToBoneIndexMap, TrackToBoneIndexMap, SampledLocalAnimPoseView);
			}

			const FReferenceSkeleton& MeshRefSkeleton = Mapping.SkinnedAsset->GetRefSkeleton();
			TConstArrayView<FTransform> MeshLocalRefPoses = MeshRefSkeleton.GetRawRefBonePose();

			for (uint32 CompactBoneIndex = 0; CompactBoneIndex < Mapping.NumCompactBones; ++CompactBoneIndex)
			{
				const int32 AnimBoneIndex = Mapping.RetargetingTables.CompactToAnim[CompactBoneIndex];
				const int32 MeshBoneIndex = BoneTables.CompactToMesh[CompactBoneIndex];

				FTransform3f MeshLocalTransform;

				if (AnimBoneIndex != INDEX_NONE)
				{
					const FTransform3f RetargetTransform = Mapping.RetargetingTables.Transform[CompactBoneIndex];

					if (SampledLocalAnimPoseBits[CompactBoneIndex])
					{
						MeshLocalTransform = FTransform3f(SampledLocalAnimPose[CompactBoneIndex]);
					}
					else
					{
						MeshLocalTransform = FTransform3f(AnimRefLocalPoses[AnimBoneIndex]);
					}

					if (Mapping.RetargetingTables.bRequiresRefPoseRetarget && CompactBoneIndex != 0)
					{
						const FQuat4f& Q0 = Mapping.RetargetingTables.RefPoseRetargetQuats[CompactBoneIndex].Get<0>();
						const FQuat4f& Q1 = Mapping.RetargetingTables.RefPoseRetargetQuats[CompactBoneIndex].Get<1>();

						FQuat4f RetargetedRotation = Q0 * MeshLocalTransform.GetRotation() * Q1;
						RetargetedRotation.Normalize();
						MeshLocalTransform.SetRotation(RetargetedRotation);
 
						if (Mapping.RetargetingTables.Mode[CompactBoneIndex] != EBoneTranslationRetargetingMode::Skeleton)
						{
							MeshLocalTransform.SetTranslation(Q0.RotateVector(MeshLocalTransform.GetTranslation()));
						}
					}

					switch (Mapping.RetargetingTables.Mode[CompactBoneIndex])
					{
						case EBoneTranslationRetargetingMode::Animation:
						{
							// Identity
						}
						break;
						case EBoneTranslationRetargetingMode::Skeleton:
						{
							MeshLocalTransform.SetTranslation(RetargetTransform.GetTranslation());
							if (CompactBoneIndex == 0)
							{
								MeshLocalTransform.SetRotation(RetargetTransform.GetRotation());
							}
						}
						break;
						case EBoneTranslationRetargetingMode::AnimationScaled:
						{
							MeshLocalTransform.ScaleTranslation(RetargetTransform.GetScale3D().X);
						}
						break;
						case EBoneTranslationRetargetingMode::AnimationRelative:
						{
							MeshLocalTransform.SetRotation(MeshLocalTransform.GetRotation() * RetargetTransform.GetRotation());
							MeshLocalTransform.SetTranslation(MeshLocalTransform.GetTranslation() + RetargetTransform.GetTranslation());
							MeshLocalTransform.SetScale3D(FVector3f(MeshLocalTransform.GetScale3D().X * RetargetTransform.GetScale3D().X));
							MeshLocalTransform.NormalizeRotation();
						}
						break;
						case EBoneTranslationRetargetingMode::OrientAndScale:
						{
							MeshLocalTransform.SetTranslation(RetargetTransform.GetRotation().RotateVector(MeshLocalTransform.GetTranslation()) * RetargetTransform.GetScale3D().X);
							break;
						}
					}
				}
				else
				{
					MeshLocalTransform = FTransform3f(MeshLocalRefPoses[MeshBoneIndex]);
				}

				const uint32 ParentIndex = BoneTables.CompactToParent[CompactBoneIndex];

				if (SampledGlobalMeshPose.IsValidIndex(ParentIndex) && ParentIndex < CompactBoneIndex)
				{
					SampledGlobalMeshPose[CompactBoneIndex] = MeshLocalTransform * SampledGlobalMeshPose[ParentIndex];
				}
				else
				{
					SampledGlobalMeshPose[CompactBoneIndex] = MeshLocalTransform;
				}
			}
		};

		TArray<FTransform3f, SceneRenderingAllocator> SourceSampledGlobalMeshPose;
		TArray<FTransform3f, SceneRenderingAllocator> TargetSampledGlobalMeshPose;
		TArray<FCompressedBoneTransform, SceneRenderingAllocator> SourceTransforms;
		TBitArray<SceneRenderingBitArrayAllocator> SourceTransformMap;

		const auto EvaluateAnimSequence = [&SourceTransforms, &SourceTransformMap, &SourceSampledGlobalMeshPose, &TargetSampledGlobalMeshPose, &DecompressPose] (
			const FBoneTables& BoneTables,
			const FInstancedSkinningSceneExtensionProxy* ExtensionProxy,
			TArrayView<FCompressedBoneTransform> Transforms,
			TArrayView<FCompressedBoneTransform> DuplicatePreviousTransforms,
			const FSequence& SourceSequence,
			const FSequence& TargetSequence,
			const FMapping& SourceMapping,
			const FMapping& TargetMapping,
			float SourceTimeOffset,
			float TargetTimeOffset,
			float BlendWeight)
		{
			DecompressPose(BoneTables, SourceMapping, SourceSequence, SourceTimeOffset, SourceSampledGlobalMeshPose);

			if (BlendWeight > 0.0f)
			{
				DecompressPose(BoneTables, TargetMapping, TargetSequence, TargetTimeOffset, TargetSampledGlobalMeshPose);
			}

			for (uint32 CompactBoneIndex = 0; CompactBoneIndex < TargetMapping.NumCompactBones; ++CompactBoneIndex)
			{
				if (BlendWeight > 0.0f)
				{
					SourceSampledGlobalMeshPose[CompactBoneIndex].BlendWith(TargetSampledGlobalMeshPose[CompactBoneIndex], BlendWeight);
					SourceSampledGlobalMeshPose[CompactBoneIndex].NormalizeRotation();
				}

				SourceSampledGlobalMeshPose[CompactBoneIndex] = TargetMapping.InvGlobalRefPoseTransforms[CompactBoneIndex] * SourceSampledGlobalMeshPose[CompactBoneIndex];
			}

			if (!BoneTables.TransformToMesh.IsEmpty())
			{
				SourceTransformMap.Init(false, TargetMapping.NumCompactBones);
				SourceTransforms.SetNumUninitialized(TargetMapping.NumCompactBones, EAllowShrinking::No);
				FCompressedBoneTransform IdentityTransform;
				SetCompressedBoneTransformIdentity(IdentityTransform);
				int32 DstTransformIndex = 0;

				for (uint32 MeshBoneIndex : BoneTables.TransformToMesh)
				{
					const int32 CompactBoneIndex = BoneTables.MeshToCompact[MeshBoneIndex];
					FCompressedBoneTransform* OutputTransform;

					if (CompactBoneIndex != INDEX_NONE)
					{
						OutputTransform = &SourceTransforms[CompactBoneIndex];

						if (!SourceTransformMap[CompactBoneIndex])
						{
							SourceTransformMap[CompactBoneIndex] = true;
							StoreCompressedBoneTransform(OutputTransform, SourceSampledGlobalMeshPose[CompactBoneIndex].ToMatrixWithScale());
						}
					}
					else
					{
						OutputTransform = &IdentityTransform;
					}

					Transforms[DstTransformIndex] = *OutputTransform;

					if (!DuplicatePreviousTransforms.IsEmpty())
					{
						DuplicatePreviousTransforms[DstTransformIndex] = *OutputTransform;
					}

					DstTransformIndex++;
				}
			}
			else
			{
				for (uint32 MeshBoneIndex = 0; MeshBoneIndex < TargetMapping.NumMeshBones; ++MeshBoneIndex)
				{
					const int32 CompactBoneIndex = BoneTables.MeshToCompact[MeshBoneIndex];
					FCompressedBoneTransform OutputTransform;

					if (CompactBoneIndex != INDEX_NONE)
					{
						StoreCompressedBoneTransform(OutputTransform, SourceSampledGlobalMeshPose[CompactBoneIndex].ToMatrixWithScale());
					}
					else
					{
						SetCompressedBoneTransformIdentity(OutputTransform);
					}

					Transforms[MeshBoneIndex] = OutputTransform;

					if (!DuplicatePreviousTransforms.IsEmpty())
					{
						DuplicatePreviousTransforms[MeshBoneIndex] = OutputTransform;
					}
				}
			}
		};

		const float GlobalTimeScale = CVarAnimSequenceTransformProviderTimeScale.GetValueOnRenderThread();
		const float DeltaTime = ViewFamily.Time.GetDeltaWorldTimeSeconds() * GlobalTimeScale;

		uint32 NumActiveTracks = 0;
		uint32 NumCurrentTransformUpdates = 0;
		uint32 NumPreviousTransformUpdates = 0;

		for (const FSkinningTransformProvider::FProviderIndirection Indirection : Indirections)
		{
			const FInstancedSkinningSceneExtensionProxy* ExtensionProxy = static_cast<FInstancedSkinningSceneExtensionProxy*>(Proxies[Indirection.Index]);
			FProxyUserData& ProxyUserData = static_cast<FProxyUserData&>(ExtensionProxy->GetUserDataChecked());
			FAnimSequenceTrackRenderPool& Tracks = ProxyUserData.Tracks;
			ProxyUserData.TrackHistories.SetNum(Tracks.GetNumTracks());

			const uint32 LODIndex     = ExtensionProxy->GetLOD();
			FProxyUserData::FLOD& LOD = ProxyUserData.LODs[LODIndex];

			const uint32 UniqueAnimationCount   = ExtensionProxy->GetUniqueAnimationCount();
			const uint32 MaxTotalTransformCount = LOD.BoneTables.NumTransforms * 2u; // Current and Previous
			const uint32 CurrentTransformIndex  = Indirection.CurrentTransformOffset  / sizeof(FCompressedBoneTransform);
			const uint32 PreviousTransformIndex = Indirection.PreviousTransformOffset / sizeof(FCompressedBoneTransform);
			const uint32 CurrentTransformSlot   = CurrentTransformIndex < PreviousTransformIndex ? 0 : 1;

			SourceSampledGlobalMeshPose.SetNumUninitialized(LOD.BoneTables.NumCompactBones, EAllowShrinking::No);
			TargetSampledGlobalMeshPose.SetNumUninitialized(LOD.BoneTables.NumCompactBones, EAllowShrinking::No);
	
			FMemMark Mark(FMemStack::Get());

			Tracks.EnumerateActiveTracks([&] (int32 TrackIndex)
			{
				FAnimSequenceTrackRenderData& Data = Tracks.GetData(TrackIndex);

				const FAnimSequenceTrackPackedData& Source = Data.GetSource();
				const FAnimSequenceTrackPackedData& Target = Data.GetTarget();

				const FMapping& SourceMapping = ProxyUserData.GetMapping(Source, LODIndex);
				const FMapping& TargetMapping = ProxyUserData.GetMapping(Target, LODIndex);
				FSequence& SourceSequence = ProxyUserData.GetSequence(Source);
				FSequence& TargetSequence = ProxyUserData.GetSequence(Target);
				
				// Dirty previous transforms means the whole allocation is dirty. Rebuild everything.
				const bool bDirtyTransformAllocation = EnumHasAnyFlags(Indirection.DirtyBoneTransforms, EDirtyBoneTransforms::Previous);
				const FTrackHistory::FUpdateResult UpdateResult = ProxyUserData.TrackHistories[TrackIndex].Update(Data, CurrentTransformSlot, bDirtyTransformAllocation);
	
				const float SourcePosition         = Source.GetPosition();
				const float SourcePreviousPosition = Source.GetPreviousPosition();
				const float TargetPosition         = Target.GetPosition();
				const float TargetPreviousPosition = Target.GetPreviousPosition();
				const float BlendWeight            = Data.GetBlendWeight();

				EPreviousBoneTransformUpdateMode UpdateMode = EPreviousBoneTransformUpdateMode::None;
				TArrayView<FCompressedBoneTransform> DstTransformsPrevious;

				if (UpdateResult.bNeedsPrevious)
				{
					UpdateMode = UpdateResult.bNeedsCurrent && UpdateResult.bNeedsPrevious && TargetPosition == TargetPreviousPosition && SourcePosition == SourcePreviousPosition
						? EPreviousBoneTransformUpdateMode::DuplicateCurrentToPrevious
						: EPreviousBoneTransformUpdateMode::UpdatePrevious;

					DstTransformsPrevious = ScatterUploader.Add_GetRef<FCompressedBoneTransform>(PreviousTransformIndex + TrackIndex * MaxTotalTransformCount, LOD.BoneTables.NumTransforms);
				}

				if (UpdateResult.bNeedsCurrent)
				{
					TArrayView<FCompressedBoneTransform> DstTransforms = ScatterUploader.Add_GetRef<FCompressedBoneTransform>(CurrentTransformIndex + TrackIndex * MaxTotalTransformCount, LOD.BoneTables.NumTransforms);
					EvaluateAnimSequence(
						LOD.BoneTables,
						ExtensionProxy,
						DstTransforms,
						UpdateMode == EPreviousBoneTransformUpdateMode::DuplicateCurrentToPrevious ? DstTransformsPrevious : TArrayView<FCompressedBoneTransform>{},
						SourceSequence, TargetSequence,
						SourceMapping, TargetMapping,
						SourcePosition, TargetPosition,
						BlendWeight);

					NumCurrentTransformUpdates++;
				}

				if (UpdateMode == EPreviousBoneTransformUpdateMode::UpdatePrevious)
				{
					EvaluateAnimSequence(
						LOD.BoneTables,
						ExtensionProxy,
						DstTransformsPrevious,
						{},
						SourceSequence, TargetSequence,
						SourceMapping, TargetMapping,
						SourcePreviousPosition, TargetPreviousPosition,
						BlendWeight);

					NumPreviousTransformUpdates++;
				}

				Data.Tick(SourceSequence.PlayLength, TargetSequence.PlayLength, DeltaTime);
				NumActiveTracks++;
			});
		}

		INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_ActiveTracks, NumActiveTracks);
		INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_CurrentTransformUpdates, NumCurrentTransformUpdates);
		INC_DWORD_STAT_BY(STAT_AnimSequenceTransformProvider_PreviousTransformUpdates, NumPreviousTransformUpdates);
	});
}