// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Chart/SolvedChartSet.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FJOULEMesh;
	struct FJOULEResult;
	struct FVizSink;

	struct FCutPipelineParams
	{
		/** Voxel resolution */
		int32 Res = 16;

		/** Greedy cut budget */
		int32 MaxCuts = 6;

		/** Init/commit solve iters */
		int32 GeomIter = 120;

		/** Per-candidate probe iters */
		int32 ProbeIters = 40;

		/** Beneficial-cut threshold */
		double Thres = 1e-3;

		/** Air-mesh weight */
		double WScaf = 0.01;
	};

	enum class EStageStatus : uint8
	{
		Ok,
		DegenerateGeometry,
		InitFailed,
		Cancelled,
	};

	struct FChartOutcome
	{
		/** How the stage ended */
		EStageStatus Status = EStageStatus::Ok;

		/** Stage and reason when Status is not Ok */
		FString Error;

		/** The solved set, complete only when Status is Ok */
		FSolvedChartSet Set;
	};

	/** The interchange mesh as the pipeline's working mesh: zero uv, identity origin, unconditioned features */
	EMeshFeatures ToInternalMesh(const FJOULEMesh& In, FMesh& OutMesh);

	/** Repair and reduce the working mesh in place; the owner of the chart invalidates its field state afterwards */
	void RepairAndReduce(const FBuildContext& Ctx, FMesh& Mesh);

	/** The summary of a solved set: every piece's energies, the aggregate trace and the AND of the validity flags */
	void FillSummary(const FBuildContext& Ctx, FSolvedChartSet& Set, FJOULEResult& Result);

	/**
	 * Reduce, build the lattice, partition a non-disk input into disk charts, solve every chart with the cut loop,
	 * the hoist and the sever recursion (serially or on Run.MaxConcurrentCharts workers), and pack the atlas. The
	 * set owns the chart from here on.
	 */
	FChartOutcome RunCutPipeline(const FBuildContext& Ctx, FChart&& Chart, const FCutPipelineParams& Params, FVizSink* Rec = nullptr);
}
