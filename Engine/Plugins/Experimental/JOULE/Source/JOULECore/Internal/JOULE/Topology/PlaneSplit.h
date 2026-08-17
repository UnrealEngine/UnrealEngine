// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"

#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace JOULE
{
	inline constexpr double GPatchBoxEpsFrac = 1e-7;
	inline constexpr double GConformSnapFrac = 0.01;
	inline constexpr double GHandoverEpsFrac = 0.15;

	struct FPlanePatchSplit
	{
		/** The mesh being split */
		const FMesh& Mesh;

		/** Signed distance to the plane per vertex (snapped to 0 within Eps) */
		VecX SignedDist;

		/** The two transverse axes */
		int32 TransverseU = 0;
		int32 TransverseV = 0;

		/** Lower corner of the patch box */
		Vec3 BoxLo = Vec3::Zero();

		/** Upper corner of the patch box */
		Vec3 BoxHi = Vec3::Zero();

		/** Patch-box tolerance */
		double Eps = 0.0;

		/** New vertex arrays (existing vertices first, Steiner points appended) */
		std::vector<std::array<double, 3>> NewRest;
		std::vector<std::array<double, 2>> NewUv;
		std::vector<int32> NewOrigin;

		/** -1 = not split; >= 0 = the Steiner vertex on that undirected edge */
		std::map<FUEdge, int32> EdgePoint;

		/** Edges whose crossing must be accepted REGARDLESS of the box test */
		std::set<FUEdge> ForcedEdges;
	};

	inline int32 SteinerPointOnEdge(FPlanePatchSplit& Split, int32 U, int32 W)
	{
		const VecX& SignedDist = Split.SignedDist;
		if (!((SignedDist(U) < 0.0 && SignedDist(W) > 0.0) || (SignedDist(U) > 0.0 && SignedDist(W) < 0.0)))
		{
			// No strict crossing on this edge.
			return -1;
		}

		const FUEdge Key = MakeUEdge(U, W);
		const auto Found = Split.EdgePoint.find(Key);
		if (Found != Split.EdgePoint.end())
		{
			return Found->second;
		}

		const FMesh& Mesh = Split.Mesh;
		const int32 TransverseU = Split.TransverseU;
		const int32 TransverseV = Split.TransverseV;

		const double T = SignedDist(U) / (SignedDist(U) - SignedDist(W));
		const double CrossU = Mesh.VRest(U, TransverseU) + T * (Mesh.VRest(W, TransverseU) - Mesh.VRest(U, TransverseU));
		const double CrossV = Mesh.VRest(U, TransverseV) + T * (Mesh.VRest(W, TransverseV) - Mesh.VRest(U, TransverseV));

		int32 PointId = -1;
		if (Split.ForcedEdges.count(Key) > 0
		    || (CrossU >= Split.BoxLo(TransverseU) - Split.Eps && CrossU <= Split.BoxHi(TransverseU) + Split.Eps
		        && CrossV >= Split.BoxLo(TransverseV) - Split.Eps && CrossV <= Split.BoxHi(TransverseV) + Split.Eps))
		{
			PointId = static_cast<int32>(Split.NewRest.size());
			Split.NewRest.push_back({Mesh.VRest(U, 0) + T * (Mesh.VRest(W, 0) - Mesh.VRest(U, 0)),
			                         Mesh.VRest(U, 1) + T * (Mesh.VRest(W, 1) - Mesh.VRest(U, 1)),
			                         Mesh.VRest(U, 2) + T * (Mesh.VRest(W, 2) - Mesh.VRest(U, 2))});
			Split.NewUv.push_back({Mesh.V(U, 0) + T * (Mesh.V(W, 0) - Mesh.V(U, 0)),
			                       Mesh.V(U, 1) + T * (Mesh.V(W, 1) - Mesh.V(U, 1))});
			Split.NewOrigin.push_back(Mesh.Origin(U));
		}

		Split.EdgePoint[Key] = PointId;

		return PointId;
	}

	inline void SplitTrianglesAlongPlanePatch(FMesh& Mesh, int32 Axis, double PlaneVal,
	                                          const Vec3& BoxLo, const Vec3& BoxHi, double Eps, double SnapEps,
	                                          std::set<int32>* OutOnPlaneVerts = nullptr,
	                                          const std::set<int32>* HandoverVerts = nullptr,
	                                          double HandoverSnapEps = 0.0)
	{
		const int32 OldVertCount = Mesh.NumVerts();

		FPlanePatchSplit Split{Mesh};
		Split.TransverseU = (Axis + 1) % 3;
		Split.TransverseV = (Axis + 2) % 3;
		Split.BoxLo = BoxLo;
		Split.BoxHi = BoxHi;
		Split.Eps = Eps;

		Split.SignedDist.resize(OldVertCount);
		for (int32 Vert = 0; Vert < OldVertCount; ++Vert)
		{
			const double Dist = Mesh.VRest(Vert, Axis) - PlaneVal;

			double Snap = SnapEps;
			if (HandoverVerts && HandoverSnapEps > SnapEps && HandoverVerts->count(Vert))
			{
				Snap = HandoverSnapEps;
			}

			Split.SignedDist(Vert) = (std::abs(Dist) < Snap) ? 0.0 : Dist;
		}

		// Seed the new arrays with the existing vertices
		for (int32 Vert = 0; Vert < OldVertCount; ++Vert)
		{
			Split.NewRest.push_back({Mesh.VRest(Vert, 0), Mesh.VRest(Vert, 1), Mesh.VRest(Vert, 2)});
			Split.NewUv.push_back({Mesh.V(Vert, 0), Mesh.V(Vert, 1)});
			Split.NewOrigin.push_back(Mesh.Origin(Vert));
		}

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const int32 Corner[3] = {Mesh.F(Tri, 0), Mesh.F(Tri, 1), Mesh.F(Tri, 2)};
			double ChordU[2];
			double ChordV[2];
			FUEdge CrossEdge[2];
			int32 NumCrossEdges = 0;
			int32 NumPts        = 0;

			for (int32 i = 0; i < 3 && NumCrossEdges < 2; ++i)
			{
				const int32 U = Corner[i];
				const int32 W = Corner[(i + 1) % 3];
				const double Du = Split.SignedDist(U);
				const double Dw = Split.SignedDist(W);

				if ((Du < 0.0 && Dw > 0.0) || (Du > 0.0 && Dw < 0.0))
				{
					const double T = Du / (Du - Dw);
					ChordU[NumPts] = Mesh.VRest(U, Split.TransverseU) + T * (Mesh.VRest(W, Split.TransverseU) - Mesh.VRest(U, Split.TransverseU));
					ChordV[NumPts] = Mesh.VRest(U, Split.TransverseV) + T * (Mesh.VRest(W, Split.TransverseV) - Mesh.VRest(U, Split.TransverseV));

					CrossEdge[NumCrossEdges] = MakeUEdge(U, W);
					++NumCrossEdges;
					++NumPts;
				}
			}

			if (NumCrossEdges == 1)
			{
				// One strict crossing: the chord runs from an on-plane (snapped) vertex to it.
				for (int32 i = 0; i < 3; ++i)
				{
					if (Split.SignedDist(Corner[i]) == 0.0)
					{
						ChordU[NumPts] = Mesh.VRest(Corner[i], Split.TransverseU);
						ChordV[NumPts] = Mesh.VRest(Corner[i], Split.TransverseV);
						++NumPts;
						break;
					}
				}
			}

			if (NumPts < 2)
			{
				continue;
			}

			const double LoU = std::min(ChordU[0], ChordU[1]);
			const double HiU = std::max(ChordU[0], ChordU[1]);
			const double LoV = std::min(ChordV[0], ChordV[1]);
			const double HiV = std::max(ChordV[0], ChordV[1]);

			if (HiU >= Split.BoxLo(Split.TransverseU) - Split.Eps && LoU <= Split.BoxHi(Split.TransverseU) + Split.Eps
			    && HiV >= Split.BoxLo(Split.TransverseV) - Split.Eps && LoV <= Split.BoxHi(Split.TransverseV) + Split.Eps)
			{
				for (int32 e = 0; e < NumCrossEdges; ++e)
				{
					Split.ForcedEdges.insert(CrossEdge[e]);
				}
			}
		}

		std::vector<std::array<int32, 3>> NewFaces;

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const int32 Corner[3] = {Mesh.F(Tri, 0), Mesh.F(Tri, 1), Mesh.F(Tri, 2)};

			// Steiner point on edge i = (Corner[i], Corner[i+1])
			int32 Point[3];

			int32 SplitCount = 0;
			for (int32 i = 0; i < 3; ++i)
			{
				Point[i] = SteinerPointOnEdge(Split, Corner[i], Corner[(i + 1) % 3]);
				if (Point[i] >= 0)
				{
					++SplitCount;
				}
			}

			if (SplitCount == 0)
			{
				NewFaces.push_back({Corner[0], Corner[1], Corner[2]});
			}
			else if (SplitCount == 1)
			{
				// Only one crossing is inside the patch: fan from it to the opposite vertex. This is also
				// the case where a vertex sits exactly on the plane and the far edge crosses.
				const int32 Edge = (Point[0] >= 0) ? 0 : ((Point[1] >= 0) ? 1 : 2);
				const int32 A = Corner[Edge];
				const int32 B = Corner[(Edge + 1) % 3];
				const int32 Opposite = Corner[(Edge + 2) % 3];

				NewFaces.push_back({A, Point[Edge], Opposite});
				NewFaces.push_back({Point[Edge], B, Opposite});
			}
			else
			{
				// Two crossings: they share the isolated vertex -> the usual 3-way split.
				const int32 Missing = (Point[0] < 0) ? 0 : ((Point[1] < 0) ? 1 : ((Point[2] < 0) ? 2 : -1));
				if (Missing < 0)
				{
					// A plane cannot cross all three edges.
					NewFaces.push_back({Corner[0], Corner[1], Corner[2]});
					continue;
				}

				// The vertex shared by the two split edges
				const int32 Isolated = (Missing + 2) % 3;

				const int32 A = Corner[Isolated];
				const int32 B = Corner[(Isolated + 1) % 3];
				const int32 D = Corner[(Isolated + 2) % 3];
				const int32 PointAB = Point[Isolated];
				const int32 PointAD = Point[(Isolated + 2) % 3];

				NewFaces.push_back({A, PointAB, PointAD});
				NewFaces.push_back({PointAB, B, D});
				NewFaces.push_back({PointAB, D, PointAD});
			}
		}

		// Write the split geometry back onto the mesh
		const int32 NewVertCount = static_cast<int32>(Split.NewRest.size());
		Mesh.VRest.resize(NewVertCount, 3);
		Mesh.V.resize(NewVertCount, 2);
		Mesh.Origin.resize(NewVertCount);

		for (int32 i = 0; i < NewVertCount; ++i)
		{
			Mesh.VRest.row(i) << Split.NewRest[i][0], Split.NewRest[i][1], Split.NewRest[i][2];
			Mesh.V.row(i) << Split.NewUv[i][0], Split.NewUv[i][1];
			Mesh.Origin(i) = Split.NewOrigin[i];
		}

		Mesh.F.resize(NewFaces.size(), 3);
		for (size_t i = 0; i < NewFaces.size(); ++i)
		{
			Mesh.F.row(i) << NewFaces[i][0], NewFaces[i][1], NewFaces[i][2];
		}

		if (!Mesh.Field.VoxOverride.empty())
		{
			for (const auto& [Edge, Point] : Split.EdgePoint)
			{
				if (Point < 0)
				{
					continue;
				}

				const auto EndU = Mesh.Field.VoxOverride.find(Edge.U);
				const auto EndW = Mesh.Field.VoxOverride.find(Edge.V);
				if (EndU != Mesh.Field.VoxOverride.end() && EndW != Mesh.Field.VoxOverride.end())
				{
					// Both endpoints are same-side lips
					Mesh.Field.VoxOverride[Point] = EndU->second;
				}
			}
		}

		if (OutOnPlaneVerts)
		{
			for (int32 Vert = 0; Vert < OldVertCount; ++Vert)
			{
				if (Split.SignedDist(Vert) == 0.0)
				{
					OutOnPlaneVerts->insert(Vert);
				}
			}

			for (const auto& [Edge, Point] : Split.EdgePoint)
			{
				if (Point >= 0)
				{
					OutOnPlaneVerts->insert(Point);
				}
			}
		}
	}
}
