// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SeamUvAssign.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FBuildContext;
	struct FJOULEResult;
	struct FSolvedChartSet;

	struct FNppCoarseAssembly
	{
		/** Rest positions */
		MatX Rest;

		/** Solved UVs */
		MatX Uv;

		/** Faces */
		MatXi F;

		/** Per vertex: chart id */
		VecXi Chart;

		/** Whether the coarse map itself is free of inverted faces */
		bool bPreInjective = true;

		/** Which of the three cases it is, for the log */
		const char* Label = "";
	};

	/** The solved coarse the transfer reads: the packed atlas, the single final, or the final charts side by side */
	FNppCoarseAssembly AssembleCoarse(const FSolvedChartSet& Set);

	void FillSource(const FNppCoarseAssembly& Coarse, FJOULEResult& Out);

	/** Every piece with a solved state placed into the coarse atlas, with the sheet each coarse face reads */
	FFieldTransferSource BuildFieldTransferSource(const FBuildContext& Ctx, FSolvedChartSet& Set, const FNppCoarseAssembly& Coarse, int32& OutSkippedPieces);
}
