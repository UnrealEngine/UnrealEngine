// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PoseSearch/PoseSearchRole.h"

struct FPoseSearchInteractionBlueprintResult;
class UMultiAnimAsset;

namespace UE::PoseSearch
{

// Experimental, this feature might be removed without warning, not for production use
POSESEARCH_API int32 GetRoleIndex(const UMultiAnimAsset* MultiAnimAsset, const FRole& Role);

// Experimental, this feature might be removed without warning, not for production use
FRoleToIndex MakeRoleToIndex(const UMultiAnimAsset* MultiAnimAsset);

// Experimental, this feature might be removed without warning, not for production use
POSESEARCH_API void CalculateFullAlignedTransforms(const FPoseSearchInteractionBlueprintResult& CurrentResult, bool bWarpUsingRootBone, TArrayView<FTransform> OutFullAlignedTransforms);

// Experimental, this feature might be removed without warning, not for production use
POSESEARCH_API FTransform CalculateDeltaAlignment(const FTransform& MeshWithoutOffset, const FTransform& MeshWithOffset, const FTransform& FullAlignedTransform, float WarpingRotationRatio, float WarpingTranslationRatio);

} // namespace UE::PoseSearch