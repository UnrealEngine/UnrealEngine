// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "HAL/Platform.h"

#include <map>
#include <set>
#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	class FCutSet;
	struct FMesh;
	struct FSurfaceFaceGraph;
	struct FVizSink;

	inline constexpr int32 GSeamGuard = 500;

	int32 BoundaryComponentLabels(const FMesh& Mesh, std::map<int32, int32>& OutLabel);

	int32 RouteOnArrangement(const FSurfaceFaceGraph& Arr, const FMesh& Mesh, const FCutSet& Cuts,
	                         const std::set<int32>& Sources, const std::set<int32>& TargetSet,
	                         bool bFarthest, std::vector<int32>& OutEdgePath);

	bool RouteSeamOpener(const FSurfaceFaceGraph& Arr, const FMesh& Mesh, const FCutSet& Cuts, std::vector<int32>& EdgePath);

	bool RouteSeamLoopConnect(const FSurfaceFaceGraph& Arr, const FMesh& Mesh, const FCutSet& Cuts,
	                          const std::map<int32, int32>& CompOf, int32 CompCount,
	                          std::vector<int32>& EdgePath);

	std::set<FUEdge> RouteSeamLegOnMesh(const FMesh& Mesh, const std::map<int32, int32>& CompOf, int32 CompCount);

	bool GridSeamOpenArrangement(const FBuildContext& Ctx, FChart& Chart, FVizSink* Sink);

	bool GridSeamOpen(const FBuildContext& Ctx, FChart& Chart, FVizSink* Sink);
}
