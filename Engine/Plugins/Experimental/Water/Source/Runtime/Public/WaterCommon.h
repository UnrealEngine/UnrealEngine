// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// Conservative global bounds on wave displacement of the water surface, padding culling bounds so geometry displaced into view is not culled.
// TODO: Could be derived from inputs in the future.
namespace WaterDisplacementBounds
{
	/** Max horizontal displacement (cm) of any surface point from its undisplaced position. */
	WATER_API float GetMaxHorizontalDisplacement();
}
