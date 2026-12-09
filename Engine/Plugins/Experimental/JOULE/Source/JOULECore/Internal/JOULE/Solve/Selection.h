// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FVizSink;

	struct FSolveMode
	{
		/** >= 0 overrides the build's PackW (islands set 0); < 0 -> use PackW */
		double PackOverride = -1.0;
	};

	struct FStepResult
	{
		/** The step committed a cut */
		bool bApplied = false;

		/** The slit that won the tournament */
		FSlit Slit;

		/** The committed cut severed the chart */
		bool bSevered = false;

		/** The disk sub-charts a severing cut produced */
		std::vector<FChart> Charts;

		/** The step stopped at the cancel poll after its probes, before any commit */
		bool bCancelled = false;
	};

	/** One greedy step: probe every candidate slit on a trial copy, commit the best one through the gate or revert */
	FStepResult GreedySlitCut(
		const FBuildContext& Ctx, FChart& Chart, double Thres = 1e-3, int32 ProbeIters = 60,
		double WScaf = 0.01, FSolveMode Mode = {}, int32 SeverDepth = 0,
		FVizSink* Rec = nullptr, int32 Step = -1);

	/**
	 * The chart's bijective init solve followed by the greedy cut loop; the trace records the energies after
	 * the init and after every committed cut. A severing commit stops the loop and hands the pieces to SeverOut.
	 */
	FCutTrace OptimizeWithSlits(
		const FBuildContext& Ctx, FChart& Chart, int32 MaxCuts = 6, int32 GeomIter = 300,
		int32 ProbeIters = 60, double Thres = 1e-3, double WScaf = 0.01,
		FSolveMode Mode = {}, std::vector<FChart>* SeverOut = nullptr, int32 SeverDepth = 0,
		FVizSink* Rec = nullptr);
}
