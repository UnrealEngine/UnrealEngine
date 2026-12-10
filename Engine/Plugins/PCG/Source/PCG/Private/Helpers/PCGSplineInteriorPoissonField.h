// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "Templates/SharedPointer.h"

/**
 * Density falloff over the interior of a closed border, seen top-down: 1 on the border, 0 through the middle of every part of the interior.
 * It is read from a smooth depth solved over the interior (Poisson's equation, with a depth of zero on the border), so it stays smooth however concave or narrow the border is.
 */
class FPCGSplineInteriorPoissonField
{
public:
	struct FParams
	{
		/** Distance between the locations the falloff will be read at. Thin parts of the interior are not solved much more finely than this. 0 solves them as finely as they need. */
		double SampleSpacing = 0.0;

		/** Minimum number of grid cells over the interior, before its thin parts are solved more finely. */
		int32 MinNumCells = 256;
	};

	/** Solves the field from the ordered points of the closed border, using only their XY components. */
	void Initialize(TConstArrayView<FVector> InBorderPoints, const FParams& InParams);

	/**
	 * Gets the falloff at the given location, which is 1 on the border and outside of it.
	 * Returns false and leaves OutFalloff unchanged if the field is not initialized or the border has no interior.
	 */
	bool FindFalloff(const FVector2D& InLocation, double& OutFalloff) const;

private:
	struct FState;

	/** Not modified once solved and shared between copies, so a field is cheap to copy and can be read from any thread. */
	TSharedPtr<const FState> State;
};
