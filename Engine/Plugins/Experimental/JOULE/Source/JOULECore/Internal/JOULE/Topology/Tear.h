// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "HAL/Platform.h"

#include <map>
#include <optional>
#include <set>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FMesh;
	struct FOnFaceEdgePredicate;

	inline constexpr double GLipSeedStep = 0.2;
	inline constexpr double GLipClampFrac = 0.5;

	struct FCutComponent
	{
		/** The component's vertices */
		std::set<int32> Verts;

		/** The cut edges belonging to it */
		std::set<FUEdge> Edges;
	};

	struct FFanComponent
	{
		/** The arc's triangles */
		std::vector<int32> Tris;
	};

	void SeparateLips(FMesh& Mesh, const std::map<int32, int32>& CopyOf);

	std::set<FUEdge> SeamEdgesOf(const FMesh& Mesh);

	/** Undirected adjacency of a cut-edge set */
	std::map<int32, std::set<int32>> CutAdj(const std::set<FUEdge>& Edges);

	/** Split a cut-edge set into its connected components */
	std::vector<FCutComponent> CutComponents(const std::set<FUEdge>& Edges);

	std::optional<std::set<FUEdge>>
	ConnectToBoundaryImpl(const FBuildContext& Ctx, const FMesh& Mesh, const std::set<FUEdge>& ArcEdges,
	                      const std::set<FUEdge>& SeamEdges, const MatX* OnFaceQ,
	                      const FOnFaceEdgePredicate* OnFacePred, bool bAvoidPriorSeams);

	int32 FindRootInMap(std::map<int32, int32>& Parents, int32 X);

	bool FanComponentLess(const FFanComponent& A, const FFanComponent& B);

	std::vector<FFanComponent>
	FanComponents(const FMesh& Mesh, int32 V, const std::vector<int32>& Tris, const std::set<FUEdge>& CutEdges);

	std::map<int32, std::set<int32>> KeepSide(const FMesh& Mesh, const std::set<FUEdge>& CutEdges);

	void GenusTearAlongArc(FChart& Chart, const std::set<FUEdge>& Cut, const MatXi& Vc, std::map<int32, int32>* OutCopyOf = nullptr);

	int32 FindRoot(std::vector<int32>& Parent, int32 Node);

	void SplitFanAtVertex(const FMesh& Mesh, MatXi& F, const std::vector<std::vector<int32>>& VertTris,
	                      const std::unordered_set<uint64>& CutEdges, int32 Vert, int32 Prev, std::vector<int32>& DupSrc);

	void AppendDuplicates(FChart& Chart, MatXi&& F, const std::vector<int32>& DupSrc);

	void CutOpenAlongPath(FChart& Chart, const std::vector<int32>& Path);
}
