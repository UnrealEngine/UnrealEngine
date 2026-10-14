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
	 * The fine uv is the solved field's trilinear read at every input vertex: no seam cut, no coarse projection,
	 * the input connectivity kept as is. Fills Result.Source and Result.Transfer.
	 */
	void VolumetricTransfer(const FBuildContext& Ctx, const FJOULEMesh& Orig, FSolvedChartSet& Set, FJOULEResult& Out, const FRunFrame& Frame);
}
