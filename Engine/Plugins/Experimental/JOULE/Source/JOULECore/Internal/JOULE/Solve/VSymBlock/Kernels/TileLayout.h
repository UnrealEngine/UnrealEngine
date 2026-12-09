// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <cstddef>

namespace JOULE
{
	struct FElementTile
	{
		/** 3 rows */
		double Nu[3][4];

		/** 1 row */
		double Area[4];

		/** 1 row */
		double R[4];

		/** 24 rows (immutable operator) */
		double GMat[24][4];

		/** 36 rows (frozen GN Hessian, rewritten per co-evolve step) */
		double Q[36][4];

		/** 8 corners x (u x4, v x4) (freeze/apply scratch) */
		double Corner[8][2][4];

		/** Pad to the 64B-granular stride */
		double Pad[4];
	};

	static constexpr int32 GTileStride = sizeof(FElementTile) / sizeof(double);

	static_assert(GTileStride == 328, "Unexpected size");
	
	static_assert(offsetof(FElementTile, Area) == 12 * sizeof(double) && offsetof(FElementTile, R) == 16 * sizeof(double) &&
	              offsetof(FElementTile, GMat) == 20 * sizeof(double) && offsetof(FElementTile, Q) == 116 * sizeof(double) &&
	              offsetof(FElementTile, Corner) == 260 * sizeof(double), "Unexpected offset");
}
