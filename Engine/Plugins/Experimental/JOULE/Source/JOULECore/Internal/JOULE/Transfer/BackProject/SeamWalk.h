// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"
#include "Templates/UnrealTemplate.h"

#include <unordered_set>
#include <vector>

namespace JOULE
{
	struct FCutWorkMesh;

	inline constexpr double GWalkParallelEps = 1e-12;
	inline constexpr double GWalkMinAdvance = 1e-9;
	inline constexpr double GWalkOvershootTol = 1e-6;
	inline constexpr double GWalkSnapTol = 1e-3;
	inline constexpr int32 GWalkGuard = 4000;
	inline constexpr int32 GWalkSnapDepthMax = 50;

	struct FPathTag
	{
		static FPathTag OfVertex(int32 V)
		{
			FPathTag Tag;
			Tag.Vertex = V;
			return Tag;
		}

		static FPathTag OfCrossing(int32 C)
		{
			FPathTag Tag;
			Tag.Crossing = C;
			return Tag;
		}

		bool IsVertex() const
		{
			return Vertex >= 0;
		}

		friend bool operator==(const FPathTag& A, const FPathTag& B)
		{
			return A.Vertex == B.Vertex && A.Crossing == B.Crossing;
		}

		friend bool operator!=(const FPathTag& A, const FPathTag& B)
		{
			return !(A == B);
		}

		/** Work-mesh vertex, or -1 */
		int32 Vertex = -1;

		/** Crossing id, or -1 */
		int32 Crossing = -1;
	};

	struct FRawCrossing
	{
		/** Packed undirected work-mesh edge */
		uint64 Edge = 0;

		/** Position along the edge from its lower to its higher vertex id */
		double Param = 0.0;

		/** The crossing point */
		Vec3 Point = Vec3::Zero();

		/** Coarse segment being realized */
		int32 Segment = -1;
	};

	enum class ESeamWalkMode : uint8
	{
		Forward,
		Reverse,
		Graph,
		Failed
	};

	struct FWalkResult
	{
		/** Tags[0] is the start vertex, Tags.back() the end vertex when bOk */
		std::vector<FPathTag> Tags;

		/** Tris[i] is the triangle the chord (Tags[i], Tags[i+1]) lies in */
		std::vector<int32> Tris;

		/** The crossings the tags index */
		std::vector<FRawCrossing> Crossings;

		/** Whether the path reached the end vertex */
		bool bOk = false;

		/** Which attempt produced it */
		ESeamWalkMode Mode = ESeamWalkMode::Failed;
	};

	Vec3 ProjectBary(const Vec3& P, const Vec3& A, const Vec3& B, const Vec3& C);

	struct FDijkstraEntry
	{
		friend bool operator>(const FDijkstraEntry& A, const FDijkstraEntry& B)
		{
			return A.Dist > B.Dist;
		}

		/** Path length so far */
		double Dist = 0.0;

		/** Work-mesh vertex */
		int32 Vert = -1;
	};

	struct FSeamWalker
	{
		explicit FSeamWalker(const FCutWorkMesh& InWork)
			: Work(InWork)
		{
		}

		void Commit(const FWalkResult& R);

		FWalkResult WalkTags(const Vec3& Pa, const Vec3& Pb, int32 StartTri, const FPathTag& StartTag, int32 EndVertex,
		                     int32 Depth, bool bAllowRescue) const;

		static bool EdgeHasVertex(uint64 Edge, int32 Vert)
		{
			return UnpackEdgeLo(Edge) == Vert || UnpackEdgeHi(Edge) == Vert;
		}

		int32 ExitTowardAdjacentEnd(int32 Tri, const Vec3& Pb, int32 EndVertex, Vec3& OutBary) const;

		int32 CornerAdjacentToEnd(int32 Tri, const FPathTag& StartTag, int32 EndVertex) const;

		std::vector<int32> GraphShortestPath(int32 Va, int32 Vb) const;

		std::vector<int32> GraphShortestPathAvoiding(int32 Va, int32 Vb, bool bAvoidBlocked, bool bAvoidCrossed) const;

		bool WalkFromFan(const Vec3& Pa, const Vec3& Pb, int32 Va, int32 Vb, bool bAllowRescue, FWalkResult& OutResult) const;

		FWalkResult WalkSegment(const Vec3& Pa, const Vec3& Pb, int32 Va, int32 Vb) const;

		/** The mesh being cut */
		const FCutWorkMesh& Work;

		/** Edges that ARE a realized segment (adjacent seam vertices, graph paths, snapped chords): no walk may cross them; grown by Commit */
		std::unordered_set<uint64> BlockedEdges;

		/** Edges an earlier segment crosses: the graph route may not run along them; grown by Commit */
		std::unordered_set<uint64> CrossedEdges;

		/** Fine vertices realizing coarse seam positions (caller-seeded); the corner rescue may not route through one */
		std::unordered_set<int32> SeamVertices;
	};
}
