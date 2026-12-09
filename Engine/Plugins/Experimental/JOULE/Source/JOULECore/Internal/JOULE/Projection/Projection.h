// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Chart/ProjectionAssets.h"

#include <string>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FSolvedChartSet;
	struct FVizSink;

	/** Bake the per-cell projection menu of one chart; bBaked false when Projection.bBake is off */
	FProjectionAssets BakeProjection(const FBuildContext& Ctx, FChart& Chart);

	/**
	 * The live opt-in stage: every piece of the set (finals then islands) is baked when Projection.bBake, the assets
	 * stored on the set aligned with AllPieces(); the pieces the atlas registered are streamed to the sink
	 */
	void BakeProjections(const FBuildContext& Ctx, FSolvedChartSet& Set, FVizSink* Rec);

	std::string PackProjectionBin(const FProjectionAssets& Assets);
}
