// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimSequenceBoundsSweep.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/SkeletonRemapping.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AttributesContainer.h"
#include "Animation/AttributesRuntime.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "Engine/SkinnedAsset.h"
#include "Misc/MemStack.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ReferenceSkeleton.h"

namespace UE::Anim::Private
{
	struct FBoundsBody
	{
		int32 MeshBoneIndex = INDEX_NONE;
		const FKAggregateGeom* AggGeom = nullptr;
	};
}

bool BuildAnimSequencePhysicsBounds(
	UAnimSequence& Sequence,
	USkinnedAsset& SkinnedAsset,
	const FAnimSequenceBoundsSweepSettings& Settings,
	FBoxSphereBounds& OutBounds)
{
	using namespace UE::Anim::Private;

	TRACE_CPUPROFILER_EVENT_SCOPE(BuildAnimSequencePhysicsBounds);

	const FReferenceSkeleton& RefSkeleton = SkinnedAsset.GetRefSkeleton();
	const int32 NumMeshBones = RefSkeleton.GetRawBoneNum();
	if (NumMeshBones == 0)
	{
		return false;
	}

	const FBoxSphereBounds AssetBounds = SkinnedAsset.GetBounds();
	FVector3f BoundsMin(AssetBounds.Origin - AssetBounds.BoxExtent);
	FVector3f BoundsMax(AssetBounds.Origin + AssetBounds.BoxExtent);

	// Resolve the bounds bodies to mesh bones once, rather than per sampled pose.
	TArray<FBoundsBody> Bodies;
	const bool bHasPhysicsAsset = SkinnedAsset.GetPhysicsAsset() != nullptr;
	if (const UPhysicsAsset* PhysicsAsset = SkinnedAsset.GetPhysicsAsset())
	{
		Bodies.Reserve(PhysicsAsset->BoundsBodies.Num());
		for (const int32 BodyIndex : PhysicsAsset->BoundsBodies)
		{
			if (!PhysicsAsset->SkeletalBodySetups.IsValidIndex(BodyIndex))
			{
				continue;
			}

			const USkeletalBodySetup* BodySetup = PhysicsAsset->SkeletalBodySetups[BodyIndex];
			const int32 MeshBoneIndex = BodySetup ? RefSkeleton.FindBoneIndex(BodySetup->BoneName) : INDEX_NONE;
			if (MeshBoneIndex != INDEX_NONE && MeshBoneIndex < NumMeshBones)
			{
				Bodies.Add(FBoundsBody{ MeshBoneIndex, &BodySetup->AggGeom });
			}
		}
	}

	// A physics asset with no usable bounds bodies contributes no animated bounds beyond the seed.
	if (bHasPhysicsAsset && Bodies.IsEmpty())
	{
		OutBounds = FBoxSphereBounds(FBox(FVector(BoundsMin), FVector(BoundsMax)));
		return true;
	}

	// With bounds bodies the evaluated set is their ancestor closure. Without a physics asset
	// every bone position contributes, so the whole skeleton is required.
	TArray<FBoneIndexType> BoneIndices;
	if (Bodies.IsEmpty() && !bHasPhysicsAsset)
	{
		BoneIndices.SetNumUninitialized(NumMeshBones);
		for (int32 MeshBoneIndex = 0; MeshBoneIndex < NumMeshBones; ++MeshBoneIndex)
		{
			BoneIndices[MeshBoneIndex] = static_cast<FBoneIndexType>(MeshBoneIndex);
		}
	}
	else
	{
		TBitArray<> ClosureMask(false, NumMeshBones);
		for (const FBoundsBody& Body : Bodies)
		{
			for (int32 MeshBoneIndex = Body.MeshBoneIndex; MeshBoneIndex != INDEX_NONE; MeshBoneIndex = RefSkeleton.GetParentIndex(MeshBoneIndex))
			{
				if (ClosureMask[MeshBoneIndex])
				{
					break;
				}
				ClosureMask[MeshBoneIndex] = true;
			}
		}

		// Ascending order guarantees parents are evaluated before their children.
		for (TConstSetBitIterator<> It(ClosureMask); It; ++It)
		{
			BoneIndices.Add(static_cast<FBoneIndexType>(It.GetIndex()));
		}
	}

	FBoneContainer BoneContainer(BoneIndices, UE::Anim::FCurveFilterSettings(), SkinnedAsset);
	TArray<FCompactPoseBoneIndex> CompactBoneIndices;
	CompactBoneIndices.Reserve(BoneIndices.Num());
	for (const FBoneIndexType MeshBoneIndex : BoneIndices)
	{
		CompactBoneIndices.Add(BoneContainer.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshBoneIndex)));
	}

	const TArray<FTransform>& RefPose = RefSkeleton.GetRawRefBonePose();

	TArray<FTransform> GlobalPose;
	GlobalPose.SetNumUninitialized(NumMeshBones);

	auto EvaluatePose = [&](double Time)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(BuildAnimSequencePhysicsBounds_Sample);

		// Some paths in the decompression code use mem stack, so make sure we put a mark here.
		FMemMark Mark(FMemStack::Get());

		FCompactPose AnimPose;
		FBlendedCurve AnimCurve;
		UE::Anim::FStackAttributeContainer AnimAttributes;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(BuildAnimSequencePhysicsBounds_SetupPoseData);
			AnimPose.SetBoneContainer(&BoneContainer);
			AnimCurve.InitFrom(BoneContainer);
		}

		FAnimExtractContext ExtractionContext(Time);
		FAnimationPoseData AnimationPoseData(AnimPose, AnimCurve, AnimAttributes);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(BuildAnimSequencePhysicsBounds_DecompressPose);
			Sequence.GetAnimationPose(AnimationPoseData, ExtractionContext);
		}

		if (Settings.RootMotionMode == EAnimSequenceRootMotionMode::Animated && !CompactBoneIndices.IsEmpty())
		{
			FTransform AnimatedRoot = Sequence.ExtractRootTrackTransform(ExtractionContext, &BoneContainer);
			const USkeleton* SourceSkeleton = Sequence.GetSkeleton();
			const USkeleton* TargetSkeleton = SkinnedAsset.GetSkeleton();
			const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton);
			if (SkeletonRemapping.IsValid() && SkeletonRemapping.RequiresReferencePoseRetarget())
			{
				AnimatedRoot = SkeletonRemapping.RetargetBoneTransformToTargetSkeleton(0, AnimatedRoot);
			}
			AnimationPoseData.GetPose()[CompactBoneIndices[0]] = AnimatedRoot;
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(BuildAnimSequencePhysicsBounds_BuildGlobalPose);
			for (int32 BoneIndexOffset = 0; BoneIndexOffset < BoneIndices.Num(); ++BoneIndexOffset)
			{
				const FBoneIndexType MeshBoneIndex = BoneIndices[BoneIndexOffset];
				const FCompactPoseBoneIndex CompactIndex = CompactBoneIndices[BoneIndexOffset];
				const int32 ParentIndex = RefSkeleton.GetParentIndex(MeshBoneIndex);
				if (ParentIndex != INDEX_NONE && ParentIndex < MeshBoneIndex)
				{
					GlobalPose[MeshBoneIndex] = AnimationPoseData.GetPose()[CompactIndex] * GlobalPose[ParentIndex];
				}
				else
				{
					GlobalPose[MeshBoneIndex] = Settings.RootMotionMode == EAnimSequenceRootMotionMode::Animated
						? AnimationPoseData.GetPose()[CompactIndex]
						: RefPose[MeshBoneIndex];
				}
			}
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(BuildAnimSequencePhysicsBounds_EvaluateBodyBounds);

		if (Bodies.IsEmpty())
		{
			if (bHasPhysicsAsset)
			{
				return;
			}

			for (const FBoneIndexType MeshBoneIndex : BoneIndices)
			{
				const FVector3f BonePosition(GlobalPose[MeshBoneIndex].GetTranslation());
				BoundsMin = FVector3f::Min(BoundsMin, BonePosition);
				BoundsMax = FVector3f::Max(BoundsMax, BonePosition);
			}
			return;
		}

		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			const FTransform& BoneTransform = GlobalPose[Bodies[BodyIndex].MeshBoneIndex];
			const FBox BodyBounds = Bodies[BodyIndex].AggGeom->CalcAABB(BoneTransform);

			BoundsMin = FVector3f::Min(BoundsMin, FVector3f(BodyBounds.Min));
			BoundsMax = FVector3f::Max(BoundsMax, FVector3f(BodyBounds.Max));
		}
	};

	const FFrameRate SamplingFrameRate = Sequence.GetSamplingFrameRate();
	const float PlayLength = Sequence.GetPlayLength();
	const int32 NumNativeFrames = FMath::Max(1, SamplingFrameRate.AsFrameTime(PlayLength).RoundToFrame().Value);

	TArray<double> SampleTimes;
	if (Settings.SampleFrameStep > 0)
	{
		const int32 FrameStep = FMath::Max(1, Settings.SampleFrameStep);
		SampleTimes.Reserve((NumNativeFrames + FrameStep - 1) / FrameStep);
		for (int32 FrameIndex = 0; FrameIndex < NumNativeFrames; FrameIndex += FrameStep)
		{
			SampleTimes.Add(SamplingFrameRate.AsSeconds(FFrameTime(FrameIndex)));
		}
	}
	else if ((Bodies.IsEmpty() && !bHasPhysicsAsset) || Settings.TargetSampleRate <= 0.0f || NumNativeFrames <= 2)
	{
		SampleTimes.Reserve(NumNativeFrames);
		for (int32 FrameIndex = 0; FrameIndex < NumNativeFrames; ++FrameIndex)
		{
			SampleTimes.Add(SamplingFrameRate.AsSeconds(FFrameTime(FrameIndex)));
		}
	}
	else
	{
		const int32 NumSamples = FMath::Clamp(FMath::CeilToInt(PlayLength * Settings.TargetSampleRate) + 1, 2, NumNativeFrames);
		SampleTimes.Reserve(NumSamples);
		for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
		{
			SampleTimes.Add(static_cast<double>(PlayLength) * SampleIndex / FMath::Max(1, NumSamples - 1));
		}
	}

	for (int32 SampleIndex = 0; SampleIndex < SampleTimes.Num(); ++SampleIndex)
	{
		EvaluatePose(SampleTimes[SampleIndex]);
	}

	OutBounds = FBoxSphereBounds(FBox(FVector(BoundsMin), FVector(BoundsMax)));
	return true;
}
