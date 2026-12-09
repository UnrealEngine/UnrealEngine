// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FReduceOptions;
	struct FWorkMesh;

	struct FClusterReduceStats
	{
		/** Occupied grid cells */
		int32 NumCells = 0;

		/** Clusters after the connectivity split */
		int32 NumClusters = 0;

		/** Fine faces spanning three clusters, duplicates included */
		int32 NumCandidateFaces = 0;

		/** Faces dropped because the reverse winding won the vote */
		int32 NumWindingDrops = 0;

		/** Faces dropped for a repeated corner or vanishing area */
		int32 NumDegenerateDrops = 0;

		/** Faces dropped around edges with more than two faces */
		int32 NumNonManifoldDrops = 0;

		/** Faces flipped into their component's winding */
		int32 NumFlips = 0;

		/** Faces dropped as unorientable */
		int32 NumOrientDrops = 0;

		/** Vertices split into one copy per fan */
		int32 NumVertSplits = 0;

		/** Boundary loops filled */
		int32 NumHolesFilled = 0;

		/** Short boundary loops left open */
		int32 NumHolesSkipped = 0;

		/** Faces dropped with a small component */
		int32 NumComponentDrops = 0;

		/** Wall seconds of the clustering */
		double ClusterSeconds = 0.0;

		/** Wall seconds of the coarse cleanup */
		double CleanSeconds = 0.0;
	};

	/** Replaces the work mesh by its grid-clustered coarse, positions in the normalised frame of Center and Diag */
	void ClusterReduce(FWorkMesh& Work, const FReduceOptions& Options, const Vec3& Center, double Diag, FClusterReduceStats& OutStats);
}
