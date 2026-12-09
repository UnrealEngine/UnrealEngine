// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Lattice/LeafGraph.h"
#include "HAL/Platform.h"

#include <map>
#include <set>
#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FMesh;

	inline const int32 GLocalCornerOffsets[8][3] = {
		{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 1, 1}, {1, 0, 0}, {1, 0, 1}, {1, 1, 0}, {1, 1, 1}
	};

	/** The grid the chart's lattice is (or will be) built in: the frozen frame, else a fit at the config's resolution */
	FVoxelGrid GridFrameOf(const FBuildContext& Ctx, const FChart& Chart);

	MatXi SampleVoxels(const FMesh& Mesh, const Vec3& PMin, double Scale, int32 Res);

	void RecordLipSideMembrane(const FBuildContext& Ctx, FChart& Chart, const FLeafGraph& LeafG, int32 LatDepth, int32 Res,
	                           const std::map<int32, int32>& CopyOf, const std::set<FUEdge>& Cut,
	                           const MatX& Qf);

	void ConformToLeaves(FChart& Chart, const FLeafGraph& G, int32 LatDepth, const Vec3& PMin,
	                     double Scale, int32 Res, const std::set<int32>& Leaves, double Eps);

	/** Inclusive fine-cell bounding box of a triangle */
	void GenusTriFineBox(const FMesh& Mesh, int32 Tri, const Vec3& PMin, double Scale, int32 Res, int32 CellsPerAxis, int32 OutLo[3], int32 OutHi[3]);

	FLeafGraph BuildUniformCellGraph(std::vector<uint64>&& SortedCells, int32 LatDepth);
}
