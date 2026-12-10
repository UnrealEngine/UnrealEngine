// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestNavMesh.h"

namespace UE::NavDrivablePath::Test
{
	/** How the rectangle cover is cut into Recast-like polygons, in world units. */
	struct FFragmentParams
	{
		/** Cut lines every this far on both axes, like Recast tile borders; 0 disables. */
		double TileSizeUU = 24.;
		/** Random cuts stop when a piece's area falls to a random fraction of this, drawn per piece. */
		double TargetArea = 30.;
		/** A cut that leaves a piece smaller than this is retried. */
		double MinAreaInSquareUU = 1.;
		/** DT_VERTS_PER_POLYGON. */
		int32 MaxVertices = 6;
		uint32 Seed = 7;
	};

	/**
	 * Cuts every rectangle of the cover at the tile lines, then by random chords down to about TargetArea, so polygons have 3 to
	 * MaxVertices vertices, varied shapes and slivers along the cuts. Portals join polygons that share a boundary segment.
	 */
	void BuildFragmentedNavMesh(const FTestGrid& Grid, const FFragmentParams& Params, FTestNavMesh& OutMesh);
}
