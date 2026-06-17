// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AbstractSkeleton/AbstractSkeletonUtils.h"

#include "BoneIndices.h"
#include "GenerationTools.h"
#include "Graph/AnimNext_LODPose.h"
#include "LODPose.h"
#include "UAF/AbstractSkeleton/LabelBinding.h"
#include "UAF/UAFSkeletonUserData.h"

namespace
{
	FBoneIndexType ResolveLabelToLODBoneIndex(const USkeleton* InSkeleton, const FUAFLabelReference& InLabel, const UE::UAF::FLODPose& InLODPose)
	{
		const FName AttributeName = UUAFSkeletonUserData::GetLabelAttributeName(InSkeleton, InLabel);
		if (AttributeName.IsNone())
		{
			return INVALID_BONE_INDEX;
		}

		const FBoneIndexType LODBoneIndex = InLODPose.FindLODBoneIndexFromBoneName(AttributeName);
		if (LODBoneIndex == INVALID_BONE_INDEX || static_cast<int32>(LODBoneIndex) >= InLODPose.LocalTransformsView.Num())
		{
			return INVALID_BONE_INDEX;
		}

		return LODBoneIndex;
	}
} // anonymous namespace

namespace UE::UAF::AbstractSkeleton
{
	bool FUtils::GetLocalSpaceTransform(const FUAFBoneTransformLabelBinding& InBinding, const USkeleton* InSkeleton, const FAnimNextGraphLODPose* InPose, FTransform& OutTransform)
	{
		if (InPose == nullptr)
		{
			return false;
		}

		const FBoneIndexType LODBoneIndex = ResolveLabelToLODBoneIndex(InSkeleton, InBinding.LabelReference, InPose->LODPose);
		if (LODBoneIndex == INVALID_BONE_INDEX)
		{
			return false;
		}

		OutTransform = InPose->LODPose.LocalTransformsView[LODBoneIndex];
		return true;
	}

	bool FUtils::GetComponentSpaceTransform(const FUAFBoneTransformLabelBinding& InBinding, const USkeleton* InSkeleton, const FAnimNextGraphLODPose* InPose, FTransform& OutComponentSpaceTransform)
	{
		if (InPose == nullptr)
		{
			return false;
		}

		const FBoneIndexType LODBoneIndex = ResolveLabelToLODBoneIndex(InSkeleton, InBinding.LabelReference, InPose->LODPose);
		if (LODBoneIndex == INVALID_BONE_INDEX)
		{
			return false;
		}

		const UE::UAF::FLODPose& LODPose = InPose->LODPose;
		return UE::UAF::FGenerationTools::GetBoneComponentSpaceTransform(
			LODPose.GetLODBoneIndexToParentLODBoneIndexMap(), LODPose.LocalTransformsView, LODBoneIndex, OutComponentSpaceTransform);
	}
} // namespace UE::UAF::AbstractSkeleton
