// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace JOULE
{
	struct FBuildContext;
	struct FJOULEResult;
	struct FRunFrame;
	struct FSolvedChartSet;

	/**
	 * Export the solved field over the packed coarse surface: the surface composed from the transfer's source with
	 * the union of every piece's decisions, the pieces' solved states carried onto it, then exported, post-processed,
	 * dilated and probed against the fine surface. Fills Result.Field and the export gap summary.
	 */
	void ExportResultField(const FBuildContext& Ctx, FSolvedChartSet& Set, const FRunFrame& Frame, FJOULEResult& Result);
}
