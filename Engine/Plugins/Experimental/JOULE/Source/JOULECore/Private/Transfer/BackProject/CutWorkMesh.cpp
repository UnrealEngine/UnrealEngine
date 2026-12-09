// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutWorkMesh.h"
#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/TriBVH.h"
#include "JOULE/Optimizer.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

namespace JOULE
{
	void FWorkEdgeTris::Add(int32 T)
	{
		if (Count < 2)
		{
			Tri[Count] = T;
		}
		++Count;
	}

	void FWorkEdgeTris::Remove(int32 T)
	{
		if (Count <= 2)
		{
			if (Tri[0] == T)
			{
				Tri[0] = Tri[1];
			}
			Tri[1] = -1;
		}
		Count = std::max(0, Count - 1);
	}

	FVertexSource ComposeVertexSources(const FVertexSource* Parts, const double* Weights, int32 NumParts)
	{
		int32 Ids[9];
		double Acc[9];
		int32 NumIds = 0;

		for (int32 Part = 0; Part < NumParts; ++Part)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 Id = Parts[Part].Vertices[k];
				if (Id < 0)
				{
					continue;
				}

				const double W = Weights[Part] * static_cast<double>(Parts[Part].Weights[k]);
				bool bFound = false;
				for (int32 i = 0; i < NumIds; ++i)
				{
					if (Ids[i] == Id)
					{
						Acc[i] += W;
						bFound = true;
						break;
					}
				}
				if (!bFound && NumIds < 9)
				{
					Ids[NumIds] = Id;
					Acc[NumIds] = W;
					++NumIds;
				}
			}
		}

		FVertexSource Out;
		double Total = 0.0;
		for (int32 Slot = 0; Slot < 3 && Slot < NumIds; ++Slot)
		{
			int32 Best = -1;
			for (int32 i = 0; i < NumIds; ++i)
			{
				if (Best < 0 || Acc[i] > Acc[Best])
				{
					Best = i;
				}
			}
			if (Best < 0)
			{
				break;
			}

			Out.Vertices[Slot] = Ids[Best];
			Out.Weights[Slot] = static_cast<float>(Acc[Best]);
			Total += Acc[Best];
			Acc[Best] = -std::numeric_limits<double>::infinity();
		}

		if (Total > 0.0)
		{
			for (int32 Slot = 0; Slot < 3; ++Slot)
			{
				Out.Weights[Slot] = static_cast<float>(Out.Weights[Slot] / Total);
			}
		}

		return Out;
	}

	void FCutWorkMesh::Init(const MatX& Rest, const MatXi& F)
	{
		NumOriginalVerts = static_cast<int32>(Rest.rows());
		NumOriginalTris = static_cast<int32>(F.rows());

		Pos.resize(NumOriginalVerts);
		Sources.resize(NumOriginalVerts);
		VertTris.assign(NumOriginalVerts, {});
		std::vector<int32> Valence(NumOriginalVerts, 0);
		for (int32 Tri = 0; Tri < NumOriginalTris; ++Tri)
		{
			++Valence[F(Tri, 0)];
			++Valence[F(Tri, 1)];
			++Valence[F(Tri, 2)];
		}
		for (int32 Vert = 0; Vert < NumOriginalVerts; ++Vert)
		{
			Pos[Vert] = Rest.row(Vert).transpose();
			Sources[Vert].Vertices[0] = Vert;
			VertTris[Vert].reserve(Valence[Vert]);
		}

		Tris.clear();
		TriOrigin.clear();
		Tris.reserve(NumOriginalTris);
		TriOrigin.reserve(NumOriginalTris);
		Descendants.clear();
		EdgeTris.clear();
		EdgeTris.reserve(static_cast<size_t>(NumOriginalTris) * 2);
		for (int32 Tri = 0; Tri < NumOriginalTris; ++Tri)
		{
			AddTri(F(Tri, 0), F(Tri, 1), F(Tri, 2), Tri);
		}
	}

	int32 FCutWorkMesh::AddVertex(const Vec3& P, const FVertexSource& Source)
	{
		Pos.push_back(P);
		Sources.push_back(Source);
		VertTris.emplace_back();

		return static_cast<int32>(Pos.size()) - 1;
	}

	int32 FCutWorkMesh::AddTri(int32 A, int32 B, int32 C, int32 Origin)
	{
		const int32 Tri = static_cast<int32>(Tris.size());
		Tris.push_back({A, B, C});
		TriOrigin.push_back(Origin);
		if (Tri != Origin)
		{
			std::vector<int32>& List = Descendants[Origin];
			if (List.empty())
			{
				List.push_back(Origin);
			}
			List.push_back(Tri);
		}
		VertTris[A].push_back(Tri);
		VertTris[B].push_back(Tri);
		VertTris[C].push_back(Tri);
		EdgeTris[PackUndirectedEdge(A, B)].Add(Tri);
		EdgeTris[PackUndirectedEdge(B, C)].Add(Tri);
		EdgeTris[PackUndirectedEdge(C, A)].Add(Tri);

		return Tri;
	}

	void FCutWorkMesh::KillTri(int32 Tri)
	{
		const std::array<int32, 3> T = Tris[Tri];
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			std::vector<int32>& List = VertTris[T[Corner]];
			List.erase(std::remove(List.begin(), List.end(), Tri), List.end());
			EdgeTris[PackUndirectedEdge(T[Corner], T[(Corner + 1) % 3])].Remove(Tri);
		}
		Tris[Tri] = {-1, -1, -1};
	}

	int32 FCutWorkMesh::FanSplit(int32 Tri, const Vec3& P, const FVertexSource& Source)
	{
		const std::array<int32, 3> T = Tris[Tri];
		const int32 Origin = TriOrigin[Tri];
		const int32 M = AddVertex(P, Source);
		KillTri(Tri);
		AddTri(T[0], T[1], M, Origin);
		AddTri(T[1], T[2], M, Origin);
		AddTri(T[2], T[0], M, Origin);

		return M;
	}

	bool FCutWorkMesh::ClosestBoundaryPoint(const Vec3& P, Vec3& OutPoint, int32& OutU, int32& OutV, double& OutT,
	                                    const std::vector<int32>* ComponentOfOriginal, int32 WantComponent) const
	{
		double BestDistSq = std::numeric_limits<double>::max();
		bool bFound = false;
		for (const std::pair<const uint64, FWorkEdgeTris>& Entry : EdgeTris)
		{
			if (Entry.second.Count != 1)
			{
				continue;
			}

			const int32 U = UnpackEdgeLo(Entry.first);
			const int32 V = UnpackEdgeHi(Entry.first);
			if (ComponentOfOriginal != nullptr && ComponentOf(U, *ComponentOfOriginal) != WantComponent)
			{
				continue;
			}
			const Vec3 D = Pos[V] - Pos[U];
			const double LenSq = D.squaredNorm();
			const double T = LenSq > 0.0 ? std::clamp((P - Pos[U]).dot(D) / LenSq, 0.0, 1.0) : 0.0;
			const Vec3 Q = Pos[U] + T * D;
			const double DistSq = (P - Q).squaredNorm();
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				OutPoint = Q;
				OutU = U;
				OutV = V;
				OutT = T;
				bFound = true;
			}
		}

		return bFound;
	}

	int32 FCutWorkMesh::Locate(const Vec3& P, const FTriBVH& OriginalBvh, Vec3& OutBary, int32 Component,
	                       const std::vector<int32>* ComponentOfOriginalTri) const
	{
		int32 OriginalTri = -1;
		Vec3 Bary = Vec3::Zero();
		double DistSq = 0.0;
		const bool bFound = Component >= 0 && ComponentOfOriginalTri != nullptr
			? OriginalBvh.ClosestWhere(P, [Component, ComponentOfOriginalTri](int32 Tri) { return (*ComponentOfOriginalTri)[Tri] == Component; }, OriginalTri, Bary, DistSq)
			: OriginalBvh.Closest(P, OriginalTri, Bary, DistSq);
		if (!bFound)
		{
			return -1;
		}

		int32 Best = -1;
		double BestDistSq = std::numeric_limits<double>::max();
		const auto Split = Descendants.find(OriginalTri);
		const std::vector<int32> Self(1, OriginalTri);
		for (int32 Tri : Split != Descendants.end() ? Split->second : Self)
		{
			if (!IsLive(Tri))
			{
				continue;
			}

			const std::array<int32, 3>& T = Tris[Tri];
			Vec3 Foot;
			Vec3 TriBary;
			ClosestOnTriangle(P, Pos[T[0]], Pos[T[1]], Pos[T[2]], Foot, TriBary);
			const double D = (P - Foot).squaredNorm();
			if (D < BestDistSq)
			{
				BestDistSq = D;
				Best = Tri;
				OutBary = TriBary;
			}
		}

		return Best;
	}

	int32 FCutWorkMesh::InsertVertex(const Vec3& P, const FTriBVH& OriginalBvh, int32 Component,
	                             const std::vector<int32>* ComponentOfOriginalTri)
	{
		Vec3 Bary;
		const int32 Tri = Locate(P, OriginalBvh, Bary, Component, ComponentOfOriginalTri);
		if (Tri < 0)
		{
			return -1;
		}

		const std::array<int32, 3> T = Tris[Tri];
		const Vec3 Foot = Bary(0) * Pos[T[0]] + Bary(1) * Pos[T[1]] + Bary(2) * Pos[T[2]];
		int32 MinCorner = 0;
		int32 MaxCorner = 0;
		for (int32 Corner = 1; Corner < 3; ++Corner)
		{
			if (Bary(Corner) < Bary(MinCorner))
			{
				MinCorner = Corner;
			}
			if (Bary(Corner) > Bary(MaxCorner))
			{
				MaxCorner = Corner;
			}
		}

		// The coarse position IS an existing fine vertex (decimation kept it): use it, splitting nothing
		if (Bary(MaxCorner) >= 1.0 - GCutInsertEdgeBaryTol)
		{
			return T[MaxCorner];
		}

		if (Bary(MinCorner) > GCutInsertEdgeBaryTol)
		{
			const FVertexSource Parts[3] = { Sources[T[0]], Sources[T[1]], Sources[T[2]] };
			const double Weights[3] = { Bary(0), Bary(1), Bary(2) };
			return FanSplit(Tri, Foot, ComposeVertexSources(Parts, Weights, 3));
		}

		// Edge landing: one vertex on the edge, both incident triangles split against it
		const int32 U = T[(MinCorner + 1) % 3];
		const int32 V = T[(MinCorner + 2) % 3];
		const double WeightSum = Bary((MinCorner + 1) % 3) + Bary((MinCorner + 2) % 3);
		const FVertexSource Parts[2] = { Sources[U], Sources[V] };
		const double Weights[2] = { WeightSum > 0.0 ? Bary((MinCorner + 1) % 3) / WeightSum : 0.5,
		                            WeightSum > 0.0 ? Bary((MinCorner + 2) % 3) / WeightSum : 0.5 };
		const int32 M = AddVertex(Weights[0] * Pos[U] + Weights[1] * Pos[V], ComposeVertexSources(Parts, Weights, 2));

		const auto Found = EdgeTris.find(PackUndirectedEdge(U, V));
		const FWorkEdgeTris Incident = Found != EdgeTris.end() ? Found->second : FWorkEdgeTris{};
		const int32 Count = std::min(Incident.Count, 2);
		for (int32 i = 0; i < Count; ++i)
		{
			const int32 Side = Incident.Tri[i];
			const std::array<int32, 3> S = Tris[Side];
			const int32 Origin = TriOrigin[Side];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 EdgeU = S[(Corner + 1) % 3];
				const int32 EdgeV = S[(Corner + 2) % 3];
				if ((EdgeU == U && EdgeV == V) || (EdgeU == V && EdgeV == U))
				{
					const int32 W = S[Corner];
					KillTri(Side);
					AddTri(W, EdgeU, M, Origin);
					AddTri(W, M, EdgeV, Origin);
					break;
				}
			}
		}

		return M;
	}
}
