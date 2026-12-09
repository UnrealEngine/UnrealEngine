// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <optional>
#include <set>
#include <vector>

namespace JOULE
{
	struct FLeafGraph;
	struct FMesh;

	inline constexpr double GOnFaceTol = 1e-5;

	struct FAxisPlane
	{
		/** Axis the plane is perpendicular to */
		int32 Axis  = -1;

		/** Integer layer along that axis */
		int32 Plane = 0;

		/** Lexicographic, matching the std::pair ordering this replaced (map/set iteration order) */
		friend bool operator<(const FAxisPlane& A, const FAxisPlane& B)
		{
			return A.Axis != B.Axis ? A.Axis < B.Axis : A.Plane < B.Plane;
		}

		/** Same axis and same layer */
		friend bool operator==(const FAxisPlane& A, const FAxisPlane& B)
		{
			return A.Axis == B.Axis && A.Plane == B.Plane;
		}
	};

	struct FDistNode
	{
		/** Distance to the node */
		double Dist = 0.0;

		/** Vertex id */
		int32 Node = -1;

		/** Distance first, node id as the tie-break */
		friend bool operator<(const FDistNode& A, const FDistNode& B)
		{
			return A.Dist != B.Dist ? A.Dist < B.Dist : A.Node < B.Node;
		}

		/** The mirror of operator<, so max-heaps pop in the old order too */
		friend bool operator>(const FDistNode& A, const FDistNode& B)
		{
			return A.Dist != B.Dist ? A.Dist > B.Dist : A.Node > B.Node;
		}
	};

	std::optional<FCutFace> LeafBoundaryFaceOfEdge(const MatX& Qf, int32 A, int32 B, int32 LatDepth, const FLeafGraph& G);

	struct FOnFaceEdgePredicate
	{
		/** Per-vertex FINE-lattice coordinates */
		const MatX* FineCoords = nullptr;

		/** Depth of that fine lattice */
		int32 LatticeDepth = 0;

		/** Leaf graph the two-distinct-leaves test consults */
		const FLeafGraph* LeafGraph = nullptr;

		/** True when the edge lies on a leaf-boundary face */
		bool IsOnFace(int32 VertA, int32 VertB) const
		{
			return static_cast<bool>(LeafBoundaryFaceOfEdge(*FineCoords, VertA, VertB, LatticeDepth, *LeafGraph));
		}
	};

	inline int32 ClampCellIndex(int32 Cell, int32 Res)
	{
		return std::max(0, std::min(Res - 1, Cell));
	}

	std::optional<FAxisPlane> OnFace(const MatX& Q, int32 A, int32 B, double Tol = GOnFaceTol);

	std::vector<int32> DijkstraPath(const FMesh& Mesh, const std::vector<int32>& Sources,
	                                const std::set<int32>& Targets,
	                                const std::set<FUEdge>& Forbid,
	                                const MatX* OnFaceQ = nullptr,
	                                const FOnFaceEdgePredicate* OnFacePred = nullptr,
	                                const std::set<int32>* BlockedVerts = nullptr,
	                                const std::vector<double>* StepWeight = nullptr);
}
