// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FDilationField;

	struct FPostProcessStats
	{
		/** Source leaves sampled */
		int32 Leaves = 0;

		/** Samples evaluated */
		int32 Samples = 0;

		/** Samples off the surface's uv before the pass */
		int32 OutsideBefore = 0;

		/** Leaves with such a sample before the pass */
		int32 LeavesBefore = 0;

		/** Leaves given corners of their own */
		int32 LeavesBoxed = 0;

		/** Boxed leaves whose own fit still left a sample off and were blended to their anchor */
		int32 LeavesBlended = 0;

		/** Max private corner move, atlas units */
		double PrivateMoveMax = 0.0;

		/** Samples still off after everything */
		int32 OutsideAfter = 0;

		/** Time of gathering the leaves near a uv boundary and their samples in reach, ms */
		double GatherMs = 0.0;

		/** Time of the first pass over every leaf, ms */
		double PassMs = 0.0;

		/** Time of the private clamps, ms */
		double PrivateMs = 0.0;
	};

	/** Move every source leaf's samples onto the surface's uv before the dilation grows from them */
	FPostProcessStats PostProcessField(const FBuildContext& Ctx, FChart& Surface, const std::vector<int32>& SourceLeafIds, double Reach,
	                                   FDilationField& Source);
}
