// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Topology/Homology.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FHandleCycle;
	struct FMesh;
	struct FVizSink;

	struct FGenusLedgerPrep
	{
		/** Voxel frame of the chart */
		FVoxelGrid Frame;

		/** Lattice depth of the arrangement */
		int32 LatDepth = 0;

		/** Surface face arrangement */
		FSurfaceFaceGraph Arr;

		/** Shadow data of the arrangement */
		FComplexShadowData Shadow;

		/** Handle ledger */
		FComplexLedger Ledger;

		/** Chart had enough faces to prepare */
		bool bPrepared = false;
	};

	/** Frame, arrangement and ledger of the chart; reads the chart only */
	FGenusLedgerPrep PrepareGenusLedger(const FBuildContext& Ctx, FChart& Chart, FVizSink* Sink);

	/** Commits every ledger generator that drops one handle; returns the cut count */
	int32 GridGenusCutArrangement(const FBuildContext& Ctx, FChart& Chart, const std::vector<int32>& HandleCycle, const FGenusLedgerPrep& Prep, FVizSink* Sink);

	int32 GridGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<FHandleCycle>& Loops, const FGenusLedgerPrep& Prep, FVizSink* Sink);

	/** Shortest genus-reducing cycle near the handle loops up to MaxLength; -1 when none */
	double ShortestGenusLoop(const FMesh& Mesh, const std::vector<FHandleCycle>& Loops, double MaxLength, std::vector<int32>& OutCycle);

	/** Tear along the shortest genus-reducing cycle in mesh space when it is no longer than MaxLength */
	bool ShortMeshGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<FHandleCycle>& Loops, double MaxLength);

	/** Tears every loop at once in mesh space, kept when the genus drops and the chart stays whole */
	bool BulkMeshGenusCut(const FBuildContext& Ctx, FChart& Chart, const std::vector<FHandleCycle>& Loops);
}
