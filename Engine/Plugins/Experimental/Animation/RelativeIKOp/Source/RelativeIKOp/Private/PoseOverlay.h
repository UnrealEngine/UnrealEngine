// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/SortedMap.h"
#include "Math/Transform.h"

// Simple overlay class for copy-on-write of Pose TArray<FTransform>
class FPoseOverlay
{
public:
	FPoseOverlay();

	// Initialize a pose overly from component-space skeleton transforms array (pose)
	void Reset(const TArray<FTransform>& InPose);

	// Return transform for bone index
	const FTransform& operator[](int32 Index) const;

	// Return the (writeable) overlay transform for the given bone index
	FTransform& OverlayTransform(int32 Index);

	// Return base pose without overlays
	const TArray<FTransform>& GetBasePose() const;

	// Check if index exists in base/overlay pose
	bool IsValidIndex(int32 Index) const;
	
	// Apply translation to all overlays matching bitmask
	void ApplyOverlayTranslation(const FVector& Delta, const TBitArray<>& MatchBones);

private:
	const TArray<FTransform>* Pose;
	TSortedMap<int32, FTransform> PoseUpdate;
};
