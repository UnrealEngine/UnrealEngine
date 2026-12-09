// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"

#include <optional>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;

	struct FCommitVerdict
	{
		/** The air mesh, when there is one, stayed injective */
		bool bAirOk = false;

		/** Injective map, injective air, one component, one manifold boundary loop */
		bool bValid = false;

		/** Packing-weighted energy change against the no-cut state */
		double Gate = 0.0;

		/** Valid and beneficial by more than the threshold */
		bool bAccept = false;
	};

	/**
	 * Judge a committed cut: the chart after the commit solve against the pre-cut blended energy V0 and empty
	 * fraction Empty0. PackNew is the candidate's empty fraction; it counts only when the chart is valid and
	 * packing is weighted.
	 */
	FCommitVerdict EvaluateCommit(const FBuildContext& Ctx, const FChart& Chart, const std::optional<FMesh>& Air,
	                              double V0, double Empty0, double VNew, double PackNew, double PackW, double Thres);
}
