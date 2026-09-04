// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutWorkMesh.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SeamWalk.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	inline constexpr double GCutEdgeDedupTol = 1e-6;
	inline constexpr double GCutAliasTol = 1e-7;
	inline constexpr double GCutCoincidentTol = 1e-9;
	inline constexpr double GCutEarAreaTol = 1e-12;
	inline constexpr double GCutEarContainTol = -1e-7;
	inline constexpr int32 GCutEarGuard = 10000;

	struct FEdgePoint
	{
		/** Packed undirected work-mesh edge */
		uint64 Edge = 0;

		/** Position along the edge from its lower to its higher vertex id */
		double Param = 0.0;

		/** The point */
		Vec3 Point = Vec3::Zero();

		/** Coarse segment whose walk placed it */
		int32 Segment = -1;

		/** Real vertex this point coincides with, or -1 */
		int32 Alias = -1;
	};

	struct FCutChord
	{
		/** Where the chord enters the triangle */
		FPathTag P;

		/** Where it leaves */
		FPathTag Q;

		/** Coarse segment it realizes */
		int32 Segment = -1;
	};

	struct FDupInfo
	{
		/** FEdgePoint id this vertex is a copy of, or -1 for every non-duplicate vertex */
		int32 Point = -1;

		/** 0 = left of the walked chord, 1 = right, -1 = undetermined (keyed by triangle instead) */
		int32 Side = -1;
	};

	struct FDupKey
	{
		friend bool operator<(const FDupKey& A, const FDupKey& B)
		{
			return A.Point != B.Point ? A.Point < B.Point : A.Side < B.Side;
		}

		/** FEdgePoint id */
		int32 Point = -1;

		/** Side of the chord, or the triangle when the side is undetermined */
		int32 Side = -1;
	};

	struct FPathRealEdge
	{
		/** Coarse segment it realizes */
		int32 Segment = -1;

		/** Start vertex in walk order */
		int32 From = -1;

		/** End vertex in walk order */
		int32 To = -1;
	};

	struct FSeamCutMesh
	{
		/** Vertex positions */
		std::vector<Vec3> Pos;

		/** Vertex provenance on the original fine vertices */
		std::vector<FVertexSource> Sources;

		/** Triangles */
		std::vector<std::array<int32, 3>> Faces;

		/** Original fine triangle each face descends from */
		std::vector<int32> FaceOrigin;

		/** Per vertex: the crossing point and side it duplicates, if any */
		std::vector<FDupInfo> DupOf;

		/** The merged crossing points */
		std::vector<FEdgePoint> EdgePoints;

		/** Chords that are existing real edges (zero-crossing, snapped, aliased, graph-routed); torn by the sector split, not the copy keying */
		std::map<FUEdge, FPathRealEdge> PathRealEdges;

		/** Real vertices the path runs through: seam vertices, snapped and aliased crossings */
		std::set<int32> PathRealVertices;

		/** Duplicates whose side could not be determined and were keyed by triangle instead */
		int32 NumSideFallbacks = 0;
	};

	struct FCutRetriangulator
	{
		FCutRetriangulator(const FCutWorkMesh& InWork, const std::vector<double>& InTriSense, FSeamCutMesh& InOut)
			: Work(InWork)
			, TriSense(InTriSense)
			, Out(InOut)
		{
		}

		Vec3 OrientedNormal(int32 Tri) const
		{
			return Work.Normal(Tri) * TriSense[Work.TriOrigin[Tri]];
		}

		Vec3 PosOf(const FPathTag& Tag) const
		{
			return Tag.IsVertex() ? Work.Pos[Tag.Vertex] : Out.EdgePoints[Tag.Crossing].Point;
		}

		void MergeCrossings(const std::vector<FRawCrossing>& Raw)
		{
			std::unordered_map<uint64, std::vector<int32>> RawOnEdge;
			for (int32 Id = 0; Id < static_cast<int32>(Raw.size()); ++Id)
			{
				RawOnEdge[Raw[Id].Edge].push_back(Id);
			}

			RawToPoint.assign(Raw.size(), -1);
			Out.EdgePoints.clear();
			PointsOnEdge.clear();

			for (std::pair<const uint64, std::vector<int32>>& Entry : RawOnEdge)
			{
				std::vector<int32>& Ids = Entry.second;
				std::sort(Ids.begin(), Ids.end(), [&Raw](int32 A, int32 B)
				{
					return Raw[A].Param < Raw[B].Param;
				});

				std::vector<int32>& Points = PointsOnEdge[Entry.first];
				for (int32 Id : Ids)
				{
					if (!Points.empty() && (Raw[Id].Point - Out.EdgePoints[Points.back()].Point).norm() < GCutEdgeDedupTol)
					{
						RawToPoint[Id] = Points.back();
						continue;
					}

					FEdgePoint Point;
					Point.Edge = Raw[Id].Edge;
					Point.Param = Raw[Id].Param;
					Point.Point = Raw[Id].Point;
					Point.Segment = Raw[Id].Segment;

					// A crossing on top of an existing vertex -- an endpoint of its edge, or a corner of either
					// incident triangle (a seam vertex fan-inserted a hair off the edge) -- IS that vertex; two
					// vertices at one position with no edge between them would leave a zero-length edge
					const auto FoundTris = Work.EdgeTris.find(Point.Edge);
					if (FoundTris != Work.EdgeTris.end())
					{
						for (int32 i = 0; i < std::min(FoundTris->second.Count, 2) && Point.Alias < 0; ++i)
						{
							for (int32 Corner : Work.Tris[FoundTris->second.Tri[i]])
							{
								if ((Point.Point - Work.Pos[Corner]).norm() < GCutAliasTol)
								{
									Point.Alias = Corner;
									break;
								}
							}
						}
					}

					RawToPoint[Id] = static_cast<int32>(Out.EdgePoints.size());
					Points.push_back(RawToPoint[Id]);
					Out.EdgePoints.push_back(Point);
				}
			}
		}

		FPathTag Resolve(const FPathTag& RawTag) const
		{
			if (RawTag.IsVertex())
			{
				return RawTag;
			}

			const int32 Point = RawToPoint[RawTag.Crossing];
			const int32 Alias = Out.EdgePoints[Point].Alias;

			return Alias >= 0 ? FPathTag::OfVertex(Alias) : FPathTag::OfCrossing(Point);
		}

		static bool Contains(const std::vector<FPathTag>& Poly, const FPathTag& Tag)
		{
			return std::find(Poly.begin(), Poly.end(), Tag) != Poly.end();
		}

		void DedupeCoincident(std::vector<FPathTag>& Poly, std::vector<FCutChord>& Chords) const
		{
			const int32 N = static_cast<int32>(Poly.size());
			std::vector<Vec3> Positions(N);
			for (int32 i = 0; i < N; ++i)
			{
				Positions[i] = PosOf(Poly[i]);
			}

			std::vector<int32> Rep(N);
			for (int32 i = 0; i < N; ++i)
			{
				Rep[i] = i;
			}
			for (int32 i = 0; i < N; ++i)
			{
				for (int32 j = i + 1; j < N; ++j)
				{
					if (Rep[j] == j && (Positions[i] - Positions[j]).norm() < GCutCoincidentTol)
					{
						Rep[j] = Rep[i];
					}
				}
			}

			bool bCollapsed = false;
			for (int32 i = 0; i < N; ++i)
			{
				bCollapsed = bCollapsed || Rep[i] != i;
			}
			if (!bCollapsed)
			{
				return;
			}

			std::vector<FPathTag> NewPoly;
			std::vector<char> Seen(N, 0);
			for (int32 i = 0; i < N; ++i)
			{
				if (!Seen[Rep[i]])
				{
					Seen[Rep[i]] = 1;
					NewPoly.push_back(Poly[Rep[i]]);
				}
			}

			std::vector<FCutChord> NewChords;
			for (const FCutChord& Chord : Chords)
			{
				FCutChord Redirected = Chord;
				for (int32 i = 0; i < N; ++i)
				{
					if (Poly[i] == Chord.P)
					{
						Redirected.P = Poly[Rep[i]];
					}
					if (Poly[i] == Chord.Q)
					{
						Redirected.Q = Poly[Rep[i]];
					}
				}
				if (Redirected.P != Redirected.Q)
				{
					NewChords.push_back(Redirected);
				}
			}

			Poly = std::move(NewPoly);
			Chords = std::move(NewChords);
		}

		void EarClip(const std::vector<FPathTag>& Poly, std::vector<std::array<FPathTag, 3>>& OutTris) const
		{
			std::vector<int32> Idx(Poly.size());
			for (int32 i = 0; i < static_cast<int32>(Poly.size()); ++i)
			{
				Idx[i] = i;
			}

			std::vector<Vec3> Positions(Poly.size());
			for (int32 i = 0; i < static_cast<int32>(Poly.size()); ++i)
			{
				Positions[i] = PosOf(Poly[i]);
			}

			for (int32 Guard = 0; Idx.size() > 3 && Guard < GCutEarGuard; ++Guard)
			{
				const int32 N = static_cast<int32>(Idx.size());
				bool bClipped = false;
				for (int32 i = 0; i < N && !bClipped; ++i)
				{
					const int32 Ip = Idx[(i + N - 1) % N];
					const int32 Ic = Idx[i];
					const int32 In = Idx[(i + 1) % N];
					const Vec3& A = Positions[Ip];
					const Vec3& B = Positions[Ic];
					const Vec3& C = Positions[In];
					if ((B - A).cross(C - A).norm() < GCutEarAreaTol)
					{
						continue;
					}

					bool bContainsOther = false;
					for (int32 K : Idx)
					{
						if (K == Ip || K == Ic || K == In)
						{
							continue;
						}

						if (ProjectBary(Positions[K], A, B, C).minCoeff() > GCutEarContainTol)
						{
							bContainsOther = true;
							break;
						}
					}
					if (bContainsOther)
					{
						continue;
					}

					OutTris.push_back({Poly[Ip], Poly[Ic], Poly[In]});
					Idx.erase(Idx.begin() + i);
					bClipped = true;
				}

				if (!bClipped)
				{
					for (int32 i = 1; i + 1 < static_cast<int32>(Idx.size()); ++i)
					{
						OutTris.push_back({Poly[Idx[0]], Poly[Idx[i]], Poly[Idx[i + 1]]});
					}
					Idx.resize(1);
					break;
				}
			}

			if (Idx.size() == 3)
			{
				OutTris.push_back({Poly[Idx[0]], Poly[Idx[1]], Poly[Idx[2]]});
			}
		}

		void SplitAndTriangulate(const std::vector<FPathTag>& Poly, const std::vector<FCutChord>& Chords,
		                         std::vector<std::array<FPathTag, 3>>& OutTris) const
		{
			for (int32 i = 0; i < static_cast<int32>(Chords.size()); ++i)
			{
				const FCutChord& Chord = Chords[i];
				if (!Contains(Poly, Chord.P) || !Contains(Poly, Chord.Q))
				{
					continue;
				}

				int32 Ip = static_cast<int32>(std::find(Poly.begin(), Poly.end(), Chord.P) - Poly.begin());
				int32 Iq = static_cast<int32>(std::find(Poly.begin(), Poly.end(), Chord.Q) - Poly.begin());
				if (Ip > Iq)
				{
					std::swap(Ip, Iq);
				}

				const int32 N = static_cast<int32>(Poly.size());
				if (Iq - Ip <= 1 || (Ip == 0 && Iq == N - 1))
				{
					continue;
				}

				std::vector<FPathTag> Poly1(Poly.begin() + Ip, Poly.begin() + Iq + 1);
				std::vector<FPathTag> Poly2(Poly.begin() + Iq, Poly.end());
				Poly2.insert(Poly2.end(), Poly.begin(), Poly.begin() + Ip + 1);

				std::vector<FCutChord> Rest(Chords);
				Rest.erase(Rest.begin() + i);
				SplitAndTriangulate(Poly1, Rest, OutTris);
				SplitAndTriangulate(Poly2, Rest, OutTris);
				return;
			}

			EarClip(Poly, OutTris);
		}

		double ChordSide(const std::array<FPathTag, 3>& Sub, const FCutChord& Chord, int32 Tri) const
		{
			const Vec3 P = PosOf(Chord.P);
			const Vec3 D = PosOf(Chord.Q) - P;
			const Vec3 Right = D.cross(OrientedNormal(Tri));
			double Best = 0.0;
			for (const FPathTag& R : Sub)
			{
				if (R == Chord.P || R == Chord.Q)
				{
					continue;
				}

				const double S = Right.dot(PosOf(R) - P);
				if (std::abs(S) > std::abs(Best))
				{
					Best = S;
				}
			}

			return Best;
		}

		int32 Realize(const FPathTag& Tag, int32 Tri, const std::array<FPathTag, 3>& Sub, const std::vector<FCutChord>& Chords)
		{
			if (Tag.IsVertex())
			{
				return Tag.Vertex;
			}

			double S = 0.0;
			for (const FCutChord& Chord : Chords)
			{
				if (Chord.P == Tag || Chord.Q == Tag)
				{
					S = ChordSide(Sub, Chord, Tri);
					if (S != 0.0)
					{
						break;
					}
				}
			}

			std::map<FDupKey, int32>& Table = S != 0.0 ? DupIds : FallbackDupIds;
			const FDupKey Key = S != 0.0 ? FDupKey{Tag.Crossing, S > 0.0 ? 1 : 0} : FDupKey{Tag.Crossing, Tri};
			const auto Found = Table.find(Key);
			if (Found != Table.end())
			{
				return Found->second;
			}

			const FEdgePoint& Point = Out.EdgePoints[Tag.Crossing];
			const int32 Lo = UnpackEdgeLo(Point.Edge);
			const int32 Hi = UnpackEdgeHi(Point.Edge);
			const FVertexSource Parts[2] = { Work.Sources[Lo], Work.Sources[Hi] };
			const double Weights[2] = { 1.0 - Point.Param, Point.Param };

			const int32 Vert = static_cast<int32>(Out.Pos.size());
			Out.Pos.push_back(Point.Point);
			Out.Sources.push_back(ComposeVertexSources(Parts, Weights, 2));
			FDupInfo Info;
			Info.Point = Tag.Crossing;
			Info.Side = S != 0.0 ? (S > 0.0 ? 1 : 0) : -1;
			Out.DupOf.push_back(Info);
			if (S == 0.0)
			{
				++Out.NumSideFallbacks;
			}
			Table.emplace(Key, Vert);

			return Vert;
		}

		void Run(const std::vector<FRawCrossing>& Raw, const std::unordered_map<int32, std::vector<FCutChord>>& ChordsPerTri)
		{
			MergeCrossings(Raw);

			Out.Pos = Work.Pos;
			Out.Sources = Work.Sources;
			Out.DupOf.assign(Work.Pos.size(), FDupInfo{});
			Out.Faces.clear();
			Out.FaceOrigin.clear();
			Out.PathRealEdges.clear();
			Out.PathRealVertices.clear();
			Out.NumSideFallbacks = 0;

			std::vector<FPathTag> Poly;
			std::vector<FCutChord> Chords;
			std::vector<std::array<FPathTag, 3>> Subs;
			for (int32 Tri = 0; Tri < static_cast<int32>(Work.Tris.size()); ++Tri)
			{
				if (!Work.IsLive(Tri))
				{
					continue;
				}

				const std::array<int32, 3>& T = Work.Tris[Tri];
				Chords.clear();
				const auto FoundChords = ChordsPerTri.find(Tri);
				if (FoundChords != ChordsPerTri.end())
				{
					for (const FCutChord& RawChord : FoundChords->second)
					{
						FCutChord Chord;
						Chord.P = Resolve(RawChord.P);
						Chord.Q = Resolve(RawChord.Q);
						Chord.Segment = RawChord.Segment;
						if (Chord.P != Chord.Q)
						{
							Chords.push_back(Chord);
						}
					}
				}

				bool bAnyPoints = false;
				for (int32 Corner = 0; Corner < 3 && !bAnyPoints; ++Corner)
				{
					bAnyPoints = PointsOnEdge.find(PackUndirectedEdge(T[Corner], T[(Corner + 1) % 3])) != PointsOnEdge.end();
				}

				if (!bAnyPoints && Chords.empty())
				{
					Out.Faces.push_back(T);
					Out.FaceOrigin.push_back(Work.TriOrigin[Tri]);
					continue;
				}

				// The triangle's boundary polygon: corners with the crossing points along each edge in between
				Poly.clear();
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 From = T[Corner];
					const int32 To = T[(Corner + 1) % 3];
					Poly.push_back(FPathTag::OfVertex(From));

					const auto FoundPoints = PointsOnEdge.find(PackUndirectedEdge(From, To));
					if (FoundPoints == PointsOnEdge.end())
					{
						continue;
					}

					const std::vector<int32>& Points = FoundPoints->second;
					const int32 NumPoints = static_cast<int32>(Points.size());
					for (int32 i = 0; i < NumPoints; ++i)
					{
						const int32 Point = From < To ? Points[i] : Points[NumPoints - 1 - i];
						const int32 Alias = Out.EdgePoints[Point].Alias;
						Poly.push_back(Alias >= 0 ? FPathTag::OfVertex(Alias) : FPathTag::OfCrossing(Point));
					}
				}

				DedupeCoincident(Poly, Chords);
				for (const FCutChord& Chord : Chords)
				{
					if (Chord.P.IsVertex())
					{
						Out.PathRealVertices.insert(Chord.P.Vertex);
					}
					if (Chord.Q.IsVertex())
					{
						Out.PathRealVertices.insert(Chord.Q.Vertex);
					}
					if (Chord.P.IsVertex() && Chord.Q.IsVertex())
					{
						Out.PathRealEdges[MakeUEdge(Chord.P.Vertex, Chord.Q.Vertex)] = FPathRealEdge{Chord.Segment, Chord.P.Vertex, Chord.Q.Vertex};
					}
				}

				if (Poly.size() < 3)
				{
					continue;
				}

				Subs.clear();
				SplitAndTriangulate(Poly, Chords, Subs);
				for (const std::array<FPathTag, 3>& Sub : Subs)
				{
					Out.Faces.push_back({Realize(Sub[0], Tri, Sub, Chords), Realize(Sub[1], Tri, Sub, Chords),
					                     Realize(Sub[2], Tri, Sub, Chords)});
					Out.FaceOrigin.push_back(Work.TriOrigin[Tri]);
				}
			}
		}

		/** The walked mesh */
		const FCutWorkMesh& Work;

		/** Per ORIGINAL fine triangle, +1/-1: component winding relative to the coarse; chord sides are measured with the fine normal flipped by this */
		const std::vector<double>& TriSense;

		/** The cut mesh being built */
		FSeamCutMesh& Out;

		/** Packed edge -> its merged points, ordered from the lower to the higher vertex id */
		std::unordered_map<uint64, std::vector<int32>> PointsOnEdge;

		/** Raw crossing -> merged point */
		std::vector<int32> RawToPoint;

		/** (point, side) -> duplicate vertex */
		std::map<FDupKey, int32> DupIds;

		/** (point, triangle) -> duplicate vertex, for chords whose side could not be determined */
		std::map<FDupKey, int32> FallbackDupIds;
	};
}
