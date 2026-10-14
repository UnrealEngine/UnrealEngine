// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace JOULE
{
	struct FChart;
	struct FMesh;

	enum class EInitTutte : uint8
	{
		Ok,
		NoBoundary,
		SolveFailed,
	};

	/**
	 * Tutte embedding: the longest boundary loop on a circle by arc length, the interior by mean-value weights.
	 * Writes V and pins the first boundary vertex on success.
	 */
	EInitTutte InitTutte(FMesh& Mesh);

	/**
	 * Collapse ill-conditioned triangles so the Tutte system stays solvable; invalidates the chart's field state
	 * when it changes the mesh. Returns the collapses.
	 */
	int32 ConformTutteConditioning(FChart& Chart);
}
