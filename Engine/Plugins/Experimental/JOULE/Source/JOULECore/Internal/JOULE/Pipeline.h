// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/Hoist.h"
#include "JOULECore/Internal/JOULE/Solve/Selection.h"
#include "JOULE/Core/JouleConfig.h"

#include <vector>

namespace JOULE
{
	struct FVizSink;

	struct FCutPipelineParams
	{
		/** Voxel resolution */
		int Res;

		/** Greedy cut budget */
		int MaxCuts;

		/** Init/commit solve iters */
		int GeomIter = 120;

		/** Per-candidate probe iters */
		int ProbeIters = 40;

		/** Beneficial-cut threshold */
		double Thres = 1e-3;

		/** Air-mesh weight */
		double WScaf = 0.01;
	};

	struct FCutPipelineResult
	{
		/** The per-step record of what was probed and accepted */
		FCutTrace Trace;

		/** The sub-charts hoisted out of the main chart */
		std::vector<FHoistIsland> Islands;

		/** The packed atlas: the FULL final coarse artifact */
		MatX  AtlasV;
		MatX  AtlasRest;
		MatXi AtlasF;
		VecXi AtlasChart;

		/** Final per-chart meshes when the genus partition split the input (>1 chart); empty => single chart */
		std::vector<FMesh> ChartMeshes;

		/** The atlas charts the viz stream registered, in atlas chart order */
		std::vector<FAtlasChartRef> AtlasCharts;

		/** Wall seconds RepairAndReduce took; everything after it is the recursive solve */
		double ReduceSeconds = 0.0;
	};

	void RepairAndReduce(const FBuildContext& Ctx, FMesh& Mesh, int32 Res);

	FCutPipelineResult RunCutPipeline(const FBuildContext& Ctx, FMesh& Mesh, const FCutPipelineParams& Params,
	                                 FVizSink* Rec = nullptr);
}
