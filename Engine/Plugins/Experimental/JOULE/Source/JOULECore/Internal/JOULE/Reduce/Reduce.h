// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"

namespace JOULE
{
	struct FReduceOptions
	{
		/** Voxel resolution the coverage and area-cap guards run at */
		int32 CoverageRes = 16;

		/** Max (triangle area / voxel cross-section) for a triangle that crosses a voxel boundary */
		double AreaCap = 0.25;

		/** Envelope radius as a fraction of the bbox diagonal; <= 0 decimates unbounded */
		double MaxError = 0.001;

		/** Emit the per-stage lines as well as the one-line summary */
		bool bVerbose = true;
	};

	struct FReduceStats
	{
		/** Before */
		int32 NumVerts0 = 0, NumFaces0 = 0;

		/** After */
		int32 NumVerts1 = 0, NumFaces1 = 0;

		/** Coincident vertices fused by the positional weld */
		int32 Welded = 0;

		/** Faces dropped as index-degenerate or duplicated */
		int32 FacesDropped = 0;

		/** Vertices duplicated to separate non-manifold fans */
		int32 FanSplits = 0;

		/** Faces re-wound by the orientation pass */
		int32 Flipped = 0;

		/** Vertices fused by the hairline-crack close */
		int32 CrackMerged = 0;

		/** Boundary edges split at a hanging vertex */
		int32 TJunctionSplits = 0;

		/** Small flat boundary loops closed as pinholes */
		int32 LoopsFilled = 0;

		/** Triangles the pinhole fill added */
		int32 FillFaces = 0;

		/** Ill-conditioned triangles cleared before decimation */
		int32 ConditionedPre = 0;

		/** Ill-conditioned triangles cleared after decimation */
		int32 ConditionedPost = 0;

		/** Edges collapsed by the decimator */
		int32 Collapses = 0;

		/** Voxels the repaired surface occupies */
		int32 OccupiedVoxels = 0;
	};

	FReduceStats ReduceMesh(FMesh& Mesh, const FReduceOptions& Options);
}
