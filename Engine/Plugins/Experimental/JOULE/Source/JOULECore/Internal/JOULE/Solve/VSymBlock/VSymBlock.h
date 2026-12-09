// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

#include <optional>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FVizSink;

	std::optional<FMesh> BijectiveSolveVSymBlock(
		const FBuildContext& Ctx, FChart& Chart,
		double WScaf = 0.01, int32 MaxIter = 200, double Reg = 1e-8,
		bool bVerbose = true, bool bProbe = false,
		FVizSink* Rec = nullptr, const char* Track = nullptr,
		int32 Step = -1, int32 Cand = -1, bool bStartAtTargetBlend = false);
}
