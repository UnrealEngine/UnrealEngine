// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Cuts/Candidates.h"
#include "JOULECore/Public/Core/JouleConfig.h"

#include <vector>

namespace JOULE
{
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

		/** Change in the blended objective vs no-cut */
		double DVeuv = 0.0;

		/** The committed cut severed the mesh */
		bool bSevered = false;

		/** The disk sub-meshes a severing cut produced */
		std::vector<FMesh> Charts;
	};

	FStepResult GreedySlitCut(
		const FBuildContext& Ctx, FMesh& Mesh, double Thres = 1e-3, int32 ProbeIters = 60,
		double WScaf = 0.01, FSolveMode Mode = {}, int32 SeverDepth = 0,
		FVizSink* Rec = nullptr, int32 Step = -1);

	struct FCutTrace
	{
		std::vector<double> Joule;
		std::vector<double> Sd;
		std::vector<int>    Comps;
		std::vector<FSlit>  Slits;
	};

	FCutTrace OptimizeWithSlits(
		const FBuildContext& Ctx, FMesh& Mesh, int32 MaxCuts = 6, int32 GeomIter = 300,
		int32 ProbeIters = 60, double Thres = 1e-3, double WScaf = 0.01,
		FSolveMode Mode = {}, std::vector<FMesh>* SeverOut = nullptr, int32 SeverDepth = 0,
		FVizSink* Rec = nullptr);
}
