// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/Selection.h"
#include "JOULE/Core/JouleConfig.h"

#include <string>
#include <vector>

namespace JOULE
{
	struct FVizSink;

	inline constexpr int32 GScopeLaneShift = 20;

	struct FScopeIdLane
	{
		explicit FScopeIdLane(int32 Lane);
		~FScopeIdLane();

		/** Lane base restored on exit */
		int32 PrevBase = -1;

		/** Lane counter restored on exit */
		int32 PrevNext = 0;
	};

	struct FSolveScope
	{
		int Id     = 0;
		int Parent = -1;
		int Depth  = 0;
		std::string Label = "main";

		/** Partition chart index this scope solves */
		int Chart = -1;
	};

	int AllocScope();

	struct FHoistIsland
	{
		/** Solved sub-chart (own VRest/V/F) */
		FMesh Mesh;

		/** Atlas ownership: chart hoisted FROM (-1 = main, else island idx) */
		int ParentChart = -1;

		/** This island's faces as indices into the PARENT chart's Mesh.F */
		std::vector<int> ParentFaces;
	};

	struct FAtlasChartRef
	{
		/** Source chart of the packed cell: -1 = main, else an index into FHoistResult::Islands */
		int32 Src = -1;

		/** Topology id (rest positions + faces) the chart's atlas event was keyed on */
		int32 Topo = -1;
	};

	struct FHoistResult
	{
		/** Cut trace of the main chart */
		FCutTrace Main;

		/** The hoisted sub-charts */
		std::vector<FHoistIsland> Islands;

		/** Packed atlas: UV, rest positions, faces, and the per-face chart id */
		MatX  AtlasV;
		MatX  AtlasRest;
		MatXi AtlasF;
		VecXi AtlasChart;

		/** The charts the atlas emission registered with the viewer, in atlas chart order */
		std::vector<FAtlasChartRef> AtlasCharts;
	};

	FHoistResult OptimizeWithHoist(
		const FBuildContext& Ctx, FMesh& Mesh, int MaxCuts = 6, int GeomIter = 300,
		int ProbeIters = 60, double Thres = 1e-3, double WScaf = 0.01,
		std::vector<FMesh>* SeverOut = nullptr, int SeverDepth = 0,
		FVizSink* Rec = nullptr, FSolveScope Sc = {});
}
