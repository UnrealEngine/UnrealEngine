// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Solve/Relax/VSymBlock/SymBlockSolver.h"
#include "JOULE/Core/JouleConfig.h"

#include <optional>

namespace JOULE
{
	struct FVizSink;

	std::optional<FMesh> BijectiveSolveVSymBlockCore(
		const FBuildContext& Ctx, FMesh& Mesh, double WScaf, int32 MaxIter, double Reg, bool bVerbose,
		bool bProbe, FSymBlockSolver& Solver,
		FVizSink* Rec = nullptr, const char* Track = nullptr, int32 Step = -1, int32 Cand = -1,
		bool bStartAtTargetBlend = false);
}
