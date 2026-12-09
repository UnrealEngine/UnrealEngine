// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"

struct FRelativePinBoneData;
struct FRetargetSkeleton;
struct FIKRetargetProcessor;

// Parent-bone transform for BoneIndex within InPose, or identity if the bone has no parent.
const FTransform& GetParentTransform(const FRetargetSkeleton& Skeleton, int32 BoneIndex, const TArray<FTransform>& InPose);

// Compute the target transform for a pinned bone from its pin settings and the current source pose.
FTransform ComputePinBoneTransform(
	const FRelativePinBoneData& PinData,
	const FVector& SourcePinScale,
	const FIKRetargetProcessor& Processor,
	const TArray<FTransform>& InSourceGlobalPose,
	const TArray<FTransform>& OutTargetGlobalPose);
