// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FVizSink;

	bool GridGenusCutArrangement(const FBuildContext& Ctx, FChart& Chart, const std::vector<int32>& HandleCycle, FVizSink* Sink);

	bool GridGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<int32>& HandleCycle, FVizSink* Sink);
}
