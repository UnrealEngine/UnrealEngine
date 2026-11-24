// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHandles/SkeletonTestHandle.h"

#include "Animation/Skeleton.h"
#include "Math/Transform.h"
#include "ReferenceSkeleton.h"

namespace UE::AnimationValidation::Tests
{
	TTestHandle<USkeleton>& TTestHandle<USkeleton>::SingleBone(const FName BoneName)
	{
		FReferenceSkeletonModifier Modifier(Object);
		Modifier.Add(FMeshBoneInfo(BoneName, BoneName.ToString(), INDEX_NONE), FTransform::Identity);

		return *this;
	}
}
