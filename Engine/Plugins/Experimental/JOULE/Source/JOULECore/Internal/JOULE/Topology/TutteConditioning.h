// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FBuildContext;
	struct FChart;

	struct FSolveEntryFrame
	{
		/** Lattice origin */
		Vec3 PMin = Vec3::Zero();

		/** Finest lattice cell width */
		double CellWidth = 0.0;
	};

	struct FSolveEntryStats
	{
		/** Edge flips applied */
		int32 Flips = 0;

		/** Edge collapses applied */
		int32 Collapses = 0;

		/** Badly shaped faces on entry */
		int32 BadBefore = 0;

		/** Worst shape on entry */
		double MinQBefore = 1.0;
	};

	int32 ConformTutteConditioning(FChart& Chart);

	FSolveEntryStats ConditionSolveEntry(FChart& Chart, const FSolveEntryFrame& Frame);

	FSolveEntryFrame SolveEntryFrameOf(const FBuildContext& Ctx, FChart& Chart);
}
