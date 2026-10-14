// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace JOULE
{
	struct FBuildContext;
	struct FJOULEMesh;
	struct FJOULEResult;
	struct FRunFrame;
	struct FSolvedChartSet;

	/**
	 * Transfer the solved coarse atlas onto the input mesh: seams torn into the fine mesh, uv assigned by walking
	 * the coarse seams, the field-consistent displacement read from every piece that carries a solved state.
	 * Fills Result.Source, Result.Transfer, the transfer gap summary and, when the config asks, the validation.
	 */
	void BackProject(const FBuildContext& Ctx, const FJOULEMesh& Orig, FSolvedChartSet& Set, FJOULEResult& Out, const FRunFrame& Frame);
}
