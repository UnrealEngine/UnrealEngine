// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

struct FManagedArrayCollection;

namespace ChaosFlesh
{
	struct FInteriorBoneWeightsParams
	{
		/** Conjugate gradient iterations per bone and tetrahedral mesh component. */
		int32 MaxIterations = 500;
		/** Conjugate gradient residual tolerance. */
		float Tolerance = 1.e-6f;
		/** Bone influences kept per filled vertex (strongest first, renormalized). */
		int32 MaxInfluences = 4;
		/** Influences below this weight are dropped before renormalizing. */
		float MinWeight = 1.e-3f;
	};

	struct FInteriorBoneWeightsStats
	{
		/** Vertices that had no bone weights and received them. */
		int32 NumFilled = 0;
		/** Vertices left without bone weights because their tetrahedral mesh component has no weighted vertex. */
		int32 NumUnreached = 0;
		/** Tetrahedral mesh components (e.g. muscles) without any weighted vertex. */
		int32 NumUnreachedComponents = 0;
	};

	/**
	 * Gives every tetrahedron vertex without bone weights (e.g. the interior vertices of a mesh whose weights were transferred to its surface)
	 * the harmonic interpolation of the existing weights: per bone, a Laplace solve over the vertex's tetrahedral mesh component with the
	 * weighted vertices held at their weight for that bone. Existing weights and kinematic flags are unchanged.
	 */
	CHAOSFLESH_API FInteriorBoneWeightsStats FillInteriorBoneWeights(FManagedArrayCollection& Collection, const FInteriorBoneWeightsParams& Params);
}
