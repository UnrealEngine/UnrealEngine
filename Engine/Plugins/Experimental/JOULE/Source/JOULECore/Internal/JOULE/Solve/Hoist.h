// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/HoistIsland.h"
#include "JOULECore/Internal/JOULE/Solve/ScopeIds.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FVizSink;

	struct FHoistResult
	{
		/** Cut trace of the main chart */
		FCutTrace Main;

		/** The hoisted sub-charts, each solved on its own */
		std::vector<FHoistIsland> Islands;

		/** Cut trace per island, island order */
		std::vector<FCutTrace> IslandTraces;
	};

	/**
	 * The cut loop on the chart, then the hoist: hot leaf regions are clipped out as islands, solved on their own
	 * and recursed into; the parent is re-tessellated on its leaves. The caller packs the pieces. A severing cut
	 * hands the pieces to SeverOut and returns before any hoist.
	 */
	FHoistResult OptimizeWithHoist(
		const FBuildContext& Ctx, FChart& Chart, int32 MaxCuts = 6, int32 GeomIter = 300,
		int32 ProbeIters = 60, double Thres = 1e-3, double WScaf = 0.01,
		std::vector<FChart>* SeverOut = nullptr, int32 SeverDepth = 0,
		FVizSink* Rec = nullptr, FSolveScope Sc = {});
}
