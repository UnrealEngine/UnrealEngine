// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace JOULE
{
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
}
