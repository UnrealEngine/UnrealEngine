// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Core/Mesh.h"
#include "JOULECore/Public/Core/JouleConfig.h"

#include <optional>

namespace JOULE
{
	struct FVizSink;

	std::optional<FMesh> BijectiveSolveVSymBlock(
		const FBuildContext& Ctx, FMesh& Mesh,
		double WScaf = 0.01, int32 MaxIter = 200, double Reg = 1e-8,
		bool bVerbose = true, bool bProbe = false,
		FVizSink* Rec = nullptr, const char* Track = nullptr,
		int32 Step = -1, int32 Cand = -1, bool bStartAtTargetBlend = false);
}
