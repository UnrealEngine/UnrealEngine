// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULE/Optimizer.h"
#include "HAL/Platform.h"

#include <array>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	struct FTriBVH;

	inline constexpr double GCutInsertEdgeBaryTol = 1e-4;

	struct FWorkEdgeTris
	{
		void Add(int32 T);

		void Remove(int32 T);

		/** The first two incident triangles */
		int32 Tri[2] = { -1, -1 };

		/** Incident live triangles; > 2 marks a non-manifold edge the walk must not cross */
		int32 Count = 0;
	};

	FVertexSource ComposeVertexSources(const FVertexSource* Parts, const double* Weights, int32 NumParts);

	struct FCutWorkMesh
	{
		void Init(const MatX& Rest, const MatXi& F);

		bool IsLive(int32 Tri) const
		{
			return Tris[Tri][0] >= 0;
		}

		int32 AddVertex(const Vec3& P, const FVertexSource& Source);

		int32 AddTri(int32 A, int32 B, int32 C, int32 Origin);

		void KillTri(int32 Tri);

		int32 OtherTri(int32 Tri, uint64 Edge) const
		{
			const auto Found = EdgeTris.find(Edge);
			if (Found == EdgeTris.end() || Found->second.Count != 2)
			{
				return -1;
			}

			return Found->second.Tri[0] == Tri ? Found->second.Tri[1] : Found->second.Tri[0];
		}

		int32 EdgeFaceCount(int32 A, int32 B) const
		{
			const auto Found = EdgeTris.find(PackUndirectedEdge(A, B));
			return Found == EdgeTris.end() ? 0 : Found->second.Count;
		}

		Vec3 Normal(int32 Tri) const
		{
			const std::array<int32, 3>& T = Tris[Tri];
			return (Pos[T[1]] - Pos[T[0]]).cross(Pos[T[2]] - Pos[T[0]]);
		}

		int32 FanSplit(int32 Tri, const Vec3& P, const FVertexSource& Source);

		int32 ComponentOf(int32 Vert, const std::vector<int32>& ComponentOfOriginal) const
		{
			const int32 Original = Sources[Vert].Vertices[0];
			return Original >= 0 ? ComponentOfOriginal[Original] : -1;
		}

		bool ClosestBoundaryPoint(const Vec3& P, Vec3& OutPoint, int32& OutU, int32& OutV, double& OutT,
		                          const std::vector<int32>* ComponentOfOriginal = nullptr, int32 WantComponent = -1) const;

		int32 Locate(const Vec3& P, const FTriBVH& OriginalBvh, Vec3& OutBary, int32 Component = -1,
		             const std::vector<int32>* ComponentOfOriginalTri = nullptr) const;

		int32 InsertVertex(const Vec3& P, const FTriBVH& OriginalBvh, int32 Component = -1,
		                   const std::vector<int32>* ComponentOfOriginalTri = nullptr);

		/** Vertex positions */
		std::vector<Vec3> Pos;

		/** Vertex provenance on the original fine vertices */
		std::vector<FVertexSource> Sources;

		/** Triangles; a killed one reads {-1, -1, -1} */
		std::vector<std::array<int32, 3>> Tris;

		/** Triangle -> the original triangle it descends from */
		std::vector<int32> TriOrigin;

		/** Vertex -> incident live triangles */
		std::vector<std::vector<int32>> VertTris;

		/** Original triangle -> itself plus every triangle split off it; absent until it is split */
		std::unordered_map<int32, std::vector<int32>> Descendants;

		/** Packed undirected edge -> its live triangles */
		std::unordered_map<uint64, FWorkEdgeTris> EdgeTris;

		/** Vertices of the fine mesh as given */
		int32 NumOriginalVerts = 0;

		/** Triangles of the fine mesh as given */
		int32 NumOriginalTris = 0;
	};
}
