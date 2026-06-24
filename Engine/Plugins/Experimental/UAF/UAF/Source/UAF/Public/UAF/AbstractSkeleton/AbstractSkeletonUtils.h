// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class USkeleton;
struct FAnimNextGraphLODPose;
struct FUAFBoneTransformLabelBinding;

namespace UE::UAF::AbstractSkeleton
{
	struct FUtils
	{
		// Resolve the binding's bone transform in local space. False if the pose is null or the label does not resolve.
		static UAF_API bool GetLocalSpaceTransform(const FUAFBoneTransformLabelBinding& InBinding, const USkeleton* InSkeleton, const FAnimNextGraphLODPose* InPose, FTransform& OutTransform);

		// Resolve the binding's bone transform in component space. False if the pose is null or the label does not resolve.
		static UAF_API bool GetComponentSpaceTransform(const FUAFBoneTransformLabelBinding& InBinding, const USkeleton* InSkeleton, const FAnimNextGraphLODPose* InPose, FTransform& OutComponentSpaceTransform);
	};
}
