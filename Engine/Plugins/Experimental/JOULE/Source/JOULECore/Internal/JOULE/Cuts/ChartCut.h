// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "HAL/Platform.h"

#include <set>
#include <string>
#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	class FFieldTopology;
	struct FLeafGraph;
	struct FMesh;
	struct FSurfaceFaceGraph;

	struct FChartCutResult
	{
		int32 AddCount = 0;
		std::string Reject;
		FCutVizData Viz;
	};

	std::vector<uint64> CollectMeshFineCells(const FMesh& Mesh, const Vec3& PMin, double Scale, int32 Res, int32 LatDepth);

	MatX FineVertexCoords(const FMesh& Mesh, const Vec3& PMin, double Scale, double FineToVox);

	int32 NearestArrangementNode(const FSurfaceFaceGraph& Arr, const Vec3& SeedQ);

	/** Energy-weighted Dijkstra from the seed node to the nearest boundary node */
	int32 RouteCurtainToBoundary(const FMesh& Mesh, const FCutSet& Cuts, const FSurfaceFaceGraph& Arr, const VecX& Sd,
	                             int32 SeedNode, std::vector<int32>& OutPrevNode,
	                             std::vector<int32>& OutPrevEdge);

	void CollectCurtainFaces(const FSurfaceFaceGraph& Arr, const FLeafGraph& SolveLeafG, int32 Target,
	                         const std::vector<int32>& PrevNode, const std::vector<int32>& PrevEdge,
	                         std::vector<FCutFace>& OutCurtain, std::set<int32>& OutCurtainLeaves);

	std::set<FUEdge> InduceCurtainSlit(const FMesh& Mesh, const MatX& Qf,
	                                   const std::vector<FCutFace>& Curtain,
	                                   const FLeafGraph& SolveLeafG, int32 LatDepth,
	                                   const Vec3& PMin, double RootWidth);

	std::set<FUEdge> ExtractSlitRidge(const FMesh& Mesh, const std::set<FUEdge>& SlitCut, int32 SeedVert,
	                                  std::string& OutReject);

	bool ConnectRidgeToBoundary(const FBuildContext& Ctx, const FMesh& Mesh,
	                            const std::set<FUEdge>& ArcEdges, const MatX& Qf,
	                            const FLeafGraph& SolveLeafG, int32 LatDepth,
	                            std::set<FUEdge>& OutSlitCut, std::string& OutReject);

	FCutVizData BuildChartCutMembraneViz(const FFieldTopology& Topology, int32 CutsBefore, const Vec3& PMin,
	                                     int32 Res, double Scale);

	/** Arrangement cut, not mesh-space */
	FChartCutResult GridChartCutArrangement(const FBuildContext& Ctx, FChart& Chart, int32 SeedVert);

	FChartCutResult RegionSlitCut(const FBuildContext& Ctx, FChart& Chart, FSlit S);
}
