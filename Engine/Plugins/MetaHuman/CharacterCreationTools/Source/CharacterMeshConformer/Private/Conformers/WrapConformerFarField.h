// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/Quat.h"
#include "Math/Vector.h"

namespace UE::CharacterMeshConformer::Private
{
	/** Best-fit rigid motion (rotation about a centroid, then translation) between two point sets. */
	struct FWeightedRigidFit
	{
		FQuat Rotation = FQuat::Identity;
		FVector SourceCentroid = FVector::ZeroVector;
		FVector TargetCentroid = FVector::ZeroVector;

		/** Moves a point from source space by the fitted rigid motion. */
		FVector3f TransformPosition(const FVector3f& InPosition) const;
	};

	/**
	 * Computes the rigid motion that best maps InSourcePoints[InIndices[i]] to InTargetPoints[InIndices[i]] in the weighted
	 * least-squares sense (weighted Kabsch). Reflections are never returned.
	 *
	 * @return false if fewer than three points carry weight, an index is out of range, or the weighted points are collinear
	 *         (or coincident) so they do not determine a rotation; OutFit is left unchanged.
	 */
	bool ComputeWeightedRigidFit(
		TConstArrayView<FVector3f> InSourcePoints,
		TConstArrayView<FVector3f> InTargetPoints,
		TConstArrayView<int32> InIndices,
		TConstArrayView<float> InWeights,
		FWeightedRigidFit& OutFit);

	/**
	 * Weight of the local wrap result for a vertex bound InDistance away from the driver surface: 1 up to InInnerDistance,
	 * 0 from InOuterDistance, with a smooth transition between. The remainder comes from the far-field rigid fit.
	 */
	float ComputeWrapWeight(float InDistance, float InInnerDistance, float InOuterDistance);
}
