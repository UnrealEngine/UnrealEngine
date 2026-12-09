// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FBuildContext;
	struct FChart;

	/**
	 * Score every carried leaf against the map: a leaf whose trilinear fit of the map (or whose SD harm since the
	 * field went live) is over tolerance and converges under subdivision is appended to the chart's refine cells.
	 * Returns the number of leaves marked.
	 */
	int32 RefineOnMapResidual(const FBuildContext& Ctx, FChart& Chart, const MatX& V);
}
