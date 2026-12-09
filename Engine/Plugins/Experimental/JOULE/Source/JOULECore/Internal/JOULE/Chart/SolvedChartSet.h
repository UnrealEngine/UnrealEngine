// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Chart/ProjectionAssets.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/HoistIsland.h"
#include "HAL/Platform.h"

#include <array>
#include <vector>

namespace JOULE
{
	struct FChartRef
	{
		/** -1 for the main chart, otherwise an island index */
		int32 Src = -1;

		/** Viz topology id of the atlas event, only when recording */
		int32 Topo = -1;
	};

	struct FSourceBoundary
	{
		/** Rest-space endpoints of the open edges */
		std::vector<std::array<Vec3, 2>> Edges;
	};

	struct FSolvedChartSet
	{
		/** The main chart when the partition did not split it, else the final charts */
		std::vector<FChart*> Finals();

		/** Finals then islands: every piece carrying a field */
		std::vector<FChart*> FieldPieces();

		/** The same order, every piece the projection and the summary see */
		std::vector<FChart*> AllPieces();

		/** The chart the pipeline solved, or the parent of the partition */
		FChart Main;

		/** Final charts when the partition split the input, empty for a single chart */
		std::vector<FChart> ChartMeshes;

		/** Cut trace per final chart, final-chart order */
		std::vector<FCutTrace> Traces;

		/** Hoisted sub-charts */
		std::vector<FHoistIsland> Islands;

		/** Cut trace per island, island order */
		std::vector<FCutTrace> IslandTraces;

		/** Slits committed by charts that severed; their traces belong to no final piece */
		int32 SeverSlits = 0;

		/** Packed atlas uv, rest, faces and per-face chart id */
		MatX AtlasV;
		MatX AtlasRest;
		MatXi AtlasF;
		VecXi AtlasChart;

		/** Atlas charts the recording registered, atlas order */
		std::vector<FChartRef> AtlasCharts;

		/** Projection assets per piece in AllPieces order, empty unless Projection.bBake */
		std::vector<FProjectionAssets> Projection;

		/** Open edges of the reduced coarse mesh before any cut */
		FSourceBoundary SourceBoundary;

		/** Wall seconds of the repair and reduce stage */
		double ReduceSeconds = 0.0;
	};
}
