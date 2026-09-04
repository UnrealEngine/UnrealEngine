// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutWorkMesh.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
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

		/** Triangle the walk was inside when it drew the chord ending here */
		int32 Tri = -1;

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

	inline Vec3 ProjectBary(const Vec3& P, const Vec3& A, const Vec3& B, const Vec3& C)
	{
		const Vec3 V0 = B - A;
		const Vec3 V1 = C - A;
		const Vec3 V2 = P - A;
		const double D00 = V0.dot(V0);
		const double D01 = V0.dot(V1);
		const double D11 = V1.dot(V1);
		const double D20 = V2.dot(V0);
		const double D21 = V2.dot(V1);
		const double Den = D00 * D11 - D01 * D01;
		if (std::abs(Den) < GWalkParallelEps)
		{
			Vec3 Foot;
			Vec3 Bary;
			ClosestOnTriangle(P, A, B, C, Foot, Bary);
			return Bary;
		}

		const double V = (D11 * D20 - D01 * D21) / Den;
		const double W = (D00 * D21 - D01 * D20) / Den;

		return Vec3(1.0 - V - W, V, W);
	}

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

		void Commit(const FWalkResult& R)
		{
			for (const FRawCrossing& Crossing : R.Crossings)
			{
				CrossedEdges.insert(Crossing.Edge);
			}
			for (int32 i = 0; i + 1 < static_cast<int32>(R.Tags.size()); ++i)
			{
				if (R.Tags[i].IsVertex() && R.Tags[i + 1].IsVertex())
				{
					BlockedEdges.insert(PackUndirectedEdge(R.Tags[i].Vertex, R.Tags[i + 1].Vertex));
				}
			}
		}

		FWalkResult WalkTags(const Vec3& Pa, const Vec3& Pb, int32 StartTri, const FPathTag& StartTag, int32 EndVertex,
		                     int32 Depth, bool bAllowRescue) const
		{
			FWalkResult R;
			R.Tags.push_back(StartTag);

			int32 Tri = StartTri;
			Vec3 Cur = Pa;
			for (int32 Guard = 0; Guard < GWalkGuard; ++Guard)
			{
				const std::array<int32, 3>& T = Work.Tris[Tri];
				const Vec3& A = Work.Pos[T[0]];
				const Vec3& B = Work.Pos[T[1]];
				const Vec3& C = Work.Pos[T[2]];

				if (T[0] == EndVertex || T[1] == EndVertex || T[2] == EndVertex)
				{
					R.Tags.push_back(FPathTag::OfVertex(EndVertex));
					R.Tris.push_back(Tri);
					R.bOk = true;
					return R;
				}

				const Vec3 BaryB = ProjectBary(Pb, A, B, C);
				const Vec3 BaryCur = ProjectBary(Cur, A, B, C);
				const Vec3 D = BaryB - BaryCur;

				double BestT = 0.0;
				int32 BestK = -1;
				for (int32 k = 0; k < 3; ++k)
				{
					if (std::abs(D(k)) < GWalkParallelEps)
					{
						continue;
					}

					const double Step = -BaryCur(k) / D(k);
					if (Step <= GWalkMinAdvance || Step > 1.0 + GWalkOvershootTol)
					{
						continue;
					}

					const Vec3 Bt = BaryCur + Step * D;
					if (Bt.minCoeff() < -GWalkSnapTol)
					{
						continue;
					}

					if (BestK < 0 || Step < BestT)
					{
						BestT = Step;
						BestK = k;
					}
				}

				Vec3 Bt = Vec3::Zero();
				int32 SnapVert = -1;
				if (BestK >= 0)
				{
					Bt = BaryCur + BestT * D;
					const int32 CornerU = (BestK + 1) % 3;
					const int32 CornerV = (BestK + 2) % 3;
					if (Bt(CornerU) >= 1.0 - GWalkSnapTol)
					{
						SnapVert = T[CornerU];
					}
					else if (Bt(CornerV) >= 1.0 - GWalkSnapTol)
					{
						SnapVert = T[CornerV];
					}
				}
				else
				{
					// The target projects inside this triangle without being one of its corners: seam positions
					// sit a little off the surface and pull their fans toward them, so a neighbouring fan can
					// overlap this one in projection. If the end vertex is right across an edge, cross there at
					// the point nearest the target; if it hangs off one of this triangle's corners, go through
					// that corner. Sub-resolution segments land this way routinely. Only once every plain
					// attempt has failed: a fan triangle whose wedge simply does not contain the direction must
					// fail so the caller moves on to the one that does.
					if (!bAllowRescue)
					{
						return R;
					}
					BestK = ExitTowardAdjacentEnd(Tri, Pb, EndVertex, Bt);
					if (BestK < 0)
					{
						SnapVert = CornerAdjacentToEnd(Tri, StartTag, EndVertex);
						if (SnapVert < 0)
						{
							return R;
						}
					}
				}

				const int32 CornerU = (BestK + 1) % 3;
				const int32 CornerV = (BestK + 2) % 3;
				const int32 U = BestK >= 0 ? T[CornerU] : -1;
				const int32 V = BestK >= 0 ? T[CornerV] : -1;

				if (SnapVert >= 0)
				{
					// Snapping from a vertex to another corner runs along that edge: it must be free of other
					// segments' crossings and realizations, or the torn edge cannot be realized
					if (R.Tags.size() == 1 && StartTag.IsVertex())
					{
						const uint64 Along = PackUndirectedEdge(StartTag.Vertex, SnapVert);
						if (CrossedEdges.count(Along) || (SnapVert != EndVertex && BlockedEdges.count(Along)))
						{
							return R;
						}
					}

					// A crossing on an edge incident to the snapped corner would give a chord running ALONG that
					// edge: the triangle across it never sees the chord, both of its sides keep the same duplicate
					// and the tear pinches shut at the corner. The previous point sees the corner directly (the
					// edge belongs to its triangle too), so drop the crossing and snap from there.
					int32 SnapTri = Tri;
					while (R.Tags.size() >= 2 && !R.Tags.back().IsVertex()
					       && EdgeHasVertex(R.Crossings[R.Tags.back().Crossing].Edge, SnapVert))
					{
						R.Tags.pop_back();
						R.Crossings.pop_back();
						SnapTri = R.Tris.back();
						R.Tris.pop_back();
					}

					R.Tags.push_back(FPathTag::OfVertex(SnapVert));
					R.Tris.push_back(SnapTri);
					if (SnapVert == EndVertex)
					{
						R.bOk = true;
						return R;
					}

					if (Depth >= GWalkSnapDepthMax)
					{
						return R;
					}

					// Plain attempts from every fan triangle first; the rescue only once none of them reaches
					FWalkResult Best;
					bool bHaveBest = false;
					for (int32 Pass = 0; Pass < (bAllowRescue ? 2 : 1) && !Best.bOk; ++Pass)
					{
						for (int32 Next : Work.VertTris[SnapVert])
						{
							if (Next == Tri)
							{
								continue;
							}

							FWalkResult Sub = WalkTags(Work.Pos[SnapVert], Pb, Next, FPathTag::OfVertex(SnapVert), EndVertex, Depth + 1, Pass == 1);
							if (Sub.bOk)
							{
								Best = std::move(Sub);
								bHaveBest = true;
								break;
							}

							if (!bHaveBest || Sub.Tris.size() > Best.Tris.size())
							{
								Best = std::move(Sub);
								bHaveBest = true;
							}
						}
					}

					if (!bHaveBest)
					{
						return R;
					}

					const int32 Offset = static_cast<int32>(R.Crossings.size());
					for (int32 i = 1; i < static_cast<int32>(Best.Tags.size()); ++i)
					{
						FPathTag Tag = Best.Tags[i];
						if (Tag.Crossing >= 0)
						{
							Tag.Crossing += Offset;
						}
						R.Tags.push_back(Tag);
					}
					R.Tris.insert(R.Tris.end(), Best.Tris.begin(), Best.Tris.end());
					R.Crossings.insert(R.Crossings.end(), Best.Crossings.begin(), Best.Crossings.end());
					R.bOk = Best.bOk;
					return R;
				}

				Bt = Bt.cwiseMax(0.0);
				Bt /= Bt.sum();
				const Vec3 Point = Bt(0) * A + Bt(1) * B + Bt(2) * C;

				FRawCrossing Crossing;
				Crossing.Edge = PackUndirectedEdge(U, V);
				if (BlockedEdges.count(Crossing.Edge))
				{
					return R;
				}
				Crossing.Point = Point;
				Crossing.Tri = Tri;
				const double AlongUV = Bt(CornerV) / (Bt(CornerU) + Bt(CornerV));
				Crossing.Param = U < V ? AlongUV : 1.0 - AlongUV;

				R.Tags.push_back(FPathTag::OfCrossing(static_cast<int32>(R.Crossings.size())));
				R.Crossings.push_back(Crossing);
				R.Tris.push_back(Tri);

				const int32 Next = Work.OtherTri(Tri, Crossing.Edge);
				if (Next < 0)
				{
					return R;
				}
				Tri = Next;
				Cur = Point;
			}

			return R;
		}

		static bool EdgeHasVertex(uint64 Edge, int32 Vert)
		{
			return UnpackEdgeLo(Edge) == Vert || UnpackEdgeHi(Edge) == Vert;
		}

		int32 ExitTowardAdjacentEnd(int32 Tri, const Vec3& Pb, int32 EndVertex, Vec3& OutBary) const
		{
			const std::array<int32, 3>& T = Work.Tris[Tri];
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 U = T[(k + 1) % 3];
				const int32 V = T[(k + 2) % 3];
				const uint64 Edge = PackUndirectedEdge(U, V);
				if (BlockedEdges.count(Edge))
				{
					continue;
				}

				const int32 Next = Work.OtherTri(Tri, Edge);
				if (Next < 0)
				{
					continue;
				}

				const std::array<int32, 3>& N = Work.Tris[Next];
				if (N[0] != EndVertex && N[1] != EndVertex && N[2] != EndVertex)
				{
					continue;
				}

				const Vec3 Along = Work.Pos[V] - Work.Pos[U];
				const double LengthSq = Along.squaredNorm();
				const double Raw = LengthSq > 0.0 ? (Pb - Work.Pos[U]).dot(Along) / LengthSq : 0.5;
				const double Param = std::min(std::max(Raw, GWalkSnapTol), 1.0 - GWalkSnapTol);
				OutBary = Vec3::Zero();
				OutBary((k + 1) % 3) = 1.0 - Param;
				OutBary((k + 2) % 3) = Param;
				return k;
			}

			return -1;
		}

		int32 CornerAdjacentToEnd(int32 Tri, const FPathTag& StartTag, int32 EndVertex) const
		{
			for (int32 W : Work.Tris[Tri])
			{
				if (W == EndVertex || (StartTag.IsVertex() && W == StartTag.Vertex) || SeamVertices.count(W))
				{
					continue;
				}

				const uint64 Edge = PackUndirectedEdge(W, EndVertex);
				if (Work.EdgeFaceCount(W, EndVertex) > 0 && !CrossedEdges.count(Edge) && !BlockedEdges.count(Edge))
				{
					return W;
				}
			}

			return -1;
		}

		std::vector<int32> GraphShortestPath(int32 Va, int32 Vb) const
		{
			std::vector<int32> Path = GraphShortestPathAvoiding(Va, Vb, true, true);
			if (Path.empty())
			{
				Path = GraphShortestPathAvoiding(Va, Vb, true, false);
			}
			if (Path.empty())
			{
				Path = GraphShortestPathAvoiding(Va, Vb, false, false);
			}

			return Path;
		}

		std::vector<int32> GraphShortestPathAvoiding(int32 Va, int32 Vb, bool bAvoidBlocked, bool bAvoidCrossed) const
		{
			std::unordered_map<int32, double> Dist;
			std::unordered_map<int32, int32> Prev;
			std::priority_queue<FDijkstraEntry, std::vector<FDijkstraEntry>, std::greater<FDijkstraEntry>> Queue;
			Dist[Va] = 0.0;
			Queue.push(FDijkstraEntry{0.0, Va});

			while (!Queue.empty())
			{
				const FDijkstraEntry Top = Queue.top();
				Queue.pop();
				if (Top.Vert == Vb)
				{
					break;
				}

				const auto Known = Dist.find(Top.Vert);
				if (Known != Dist.end() && Top.Dist > Known->second)
				{
					continue;
				}

				for (int32 Tri : Work.VertTris[Top.Vert])
				{
					for (int32 W : Work.Tris[Tri])
					{
						if (W == Top.Vert)
						{
							continue;
						}

						const uint64 Edge = PackUndirectedEdge(Top.Vert, W);
						if ((bAvoidBlocked && BlockedEdges.count(Edge)) || (bAvoidCrossed && CrossedEdges.count(Edge)))
						{
							continue;
						}

						const double Cand = Top.Dist + (Work.Pos[Top.Vert] - Work.Pos[W]).norm();
						const auto Cur = Dist.find(W);
						if (Cur == Dist.end() || Cand < Cur->second)
						{
							Dist[W] = Cand;
							Prev[W] = Top.Vert;
							Queue.push(FDijkstraEntry{Cand, W});
						}
					}
				}
			}

			std::vector<int32> Path;
			if (Prev.find(Vb) == Prev.end())
			{
				return Path;
			}

			for (int32 V = Vb; V != Va; V = Prev[V])
			{
				Path.push_back(V);
			}
			Path.push_back(Va);
			std::reverse(Path.begin(), Path.end());

			return Path;
		}

		bool WalkFromFan(const Vec3& Pa, const Vec3& Pb, int32 Va, int32 Vb, bool bAllowRescue, FWalkResult& OutResult) const
		{
			for (int32 Start : Work.VertTris[Va])
			{
				FWalkResult R = WalkTags(Pa, Pb, Start, FPathTag::OfVertex(Va), Vb, 0, bAllowRescue);
				if (R.bOk)
				{
					OutResult = std::move(R);
					return true;
				}
			}

			return false;
		}

		FWalkResult WalkSegment(const Vec3& Pa, const Vec3& Pb, int32 Va, int32 Vb) const
		{
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				const bool bAllowRescue = Pass == 1;
				FWalkResult R;
				if (WalkFromFan(Pa, Pb, Va, Vb, bAllowRescue, R))
				{
					R.Mode = ESeamWalkMode::Forward;
					return R;
				}
				if (WalkFromFan(Pb, Pa, Vb, Va, bAllowRescue, R))
				{
					std::reverse(R.Tags.begin(), R.Tags.end());
					std::reverse(R.Tris.begin(), R.Tris.end());
					R.Mode = ESeamWalkMode::Reverse;
					return R;
				}
			}

			FWalkResult R;
			const std::vector<int32> Path = GraphShortestPath(Va, Vb);
			if (Path.size() >= 2)
			{
				for (int32 i = 0; i < static_cast<int32>(Path.size()); ++i)
				{
					R.Tags.push_back(FPathTag::OfVertex(Path[i]));
					if (i + 1 < static_cast<int32>(Path.size()))
					{
						const auto Found = Work.EdgeTris.find(PackUndirectedEdge(Path[i], Path[i + 1]));
						R.Tris.push_back(Found != Work.EdgeTris.end() ? Found->second.Tri[0] : -1);
					}
				}
				R.bOk = true;
				R.Mode = ESeamWalkMode::Graph;
			}

			return R;
		}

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
