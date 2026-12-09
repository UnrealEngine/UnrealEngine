// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "HAL/Platform.h"

#include <map>
#include <set>
#include <vector>

namespace JOULE
{
	struct FChart;
	struct FMesh;
	struct FSurfaceFaceGraph;

	inline constexpr int32 GArcBridgeMaxEdges = 32;

	struct FRealizeMiss
	{
		FUEdge Edge{-1, -1};

		/** Plane the shared membership was on */
		int32 Axis  = -1;
		int32 Plane = 0;

		/** Rejected by the straddle test (both triangles one side); otherwise the bin key missed */
		bool bStraddleFail = false;

		/** Fine cell the edge midpoint binned into (bin misses only) */
		int32 Cell[3] = {0, 0, 0};
	};

	struct FEmbedSegment
	{
		int32 NodeA = -1;
		int32 NodeB = -1;

		/** The voxel face the segment lies on: the authoritative unit of both cut and decoupling */
		FCutFace Face;
	};

	static const std::vector<int32>& NeighborsOf(const std::map<int32, std::vector<int32>>& Nbr, int32 Vert)
	{
		const std::map<int32, std::vector<int32>>::const_iterator Found = Nbr.find(Vert);
		JOULE_CHECK(Found != Nbr.end());
		return Found->second;
	}

	bool PruneArcToRegular(std::set<FUEdge>& Arc);

	std::vector<FCutFace> FacesOfPath(const std::vector<FEmbedSegment>& Segments);

	std::set<FUEdge> ExtractSeamLegPath(const std::set<FUEdge>& Arc, const std::map<int32, int32>& BoundaryCompOf, bool bOpener);

	std::set<FUEdge> BridgeArcToLoopOnMesh(const FMesh& Mesh, const std::set<FUEdge>& Arc);

	std::set<FUEdge> RealizeCutFaces(FChart& Chart, const std::vector<FCutFace>& Faces,
	                                 const Vec3& PMin, double Scale, int32 Res, int32 LatDepth,
	                                 std::vector<FRealizeMiss>* OutMisses = nullptr);

	std::vector<FEmbedSegment> SegmentsOfPath(const FSurfaceFaceGraph& Arr, const std::vector<int32>& EdgePath);

	bool EdgeOnRecordedCutFace(const FMesh& Mesh, const FCutSet& Cuts, const FUEdge& Edge,
	                           const Vec3& PMin, double Scale, int32 Res);
}
