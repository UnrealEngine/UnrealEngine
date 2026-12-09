// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Topology/PlaneSplit.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <set>
#include <vector>

namespace JOULE
{
	int32 SteinerPointOnEdge(FPlanePatchSplit& Split, int32 U, int32 W)
	{
		const VecX& SignedDist = Split.SignedDist;
		if (!((SignedDist(U) < 0.0 && SignedDist(W) > 0.0) || (SignedDist(U) > 0.0 && SignedDist(W) < 0.0)))
		{
			// No strict crossing on this edge.
			return -1;
		}

		const uint64 Key = PackUndirectedEdge(U, W);
		const auto Found = Split.EdgePoint.find(Key);
		if (Found != Split.EdgePoint.end())
		{
			return Found->second;
		}

		const FPlaneSplitMesh& Mesh = Split.Mesh;
		const int32 TransverseU = Split.TransverseU;
		const int32 TransverseV = Split.TransverseV;

		const double T = SignedDist(U) / (SignedDist(U) - SignedDist(W));
		const double CrossU = Mesh.RestAt(U, TransverseU) + T * (Mesh.RestAt(W, TransverseU) - Mesh.RestAt(U, TransverseU));
		const double CrossV = Mesh.RestAt(U, TransverseV) + T * (Mesh.RestAt(W, TransverseV) - Mesh.RestAt(U, TransverseV));

		int32 PointId = -1;
		if (Split.ForcedEdges.count(Key) > 0 || Split.Overlaps(CrossU, CrossU, CrossV, CrossV))
		{
			PointId = Split.BaseVertCount + static_cast<int32>(Split.NewRest.size());
			Split.NewRest.push_back({Mesh.RestAt(U, 0) + T * (Mesh.RestAt(W, 0) - Mesh.RestAt(U, 0)),
			                         Mesh.RestAt(U, 1) + T * (Mesh.RestAt(W, 1) - Mesh.RestAt(U, 1)),
			                         Mesh.RestAt(U, 2) + T * (Mesh.RestAt(W, 2) - Mesh.RestAt(U, 2))});
			Split.NewUv.push_back({Mesh.UvAt(U, 0) + T * (Mesh.UvAt(W, 0) - Mesh.UvAt(U, 0)),
			                       Mesh.UvAt(U, 1) + T * (Mesh.UvAt(W, 1) - Mesh.UvAt(U, 1))});
			Split.NewOrigin.push_back(Mesh.Origin[U]);
		}

		Split.EdgePoint[Key] = PointId;

		return PointId;
	}

	FPlaneSplitMesh ToSplitMesh(const FMesh& Mesh)
	{
		FPlaneSplitMesh Work;
		const int32 NumV = Mesh.NumVerts();
		const int32 NumF = Mesh.NumFaces();
		Work.Rest.resize(3 * static_cast<size_t>(NumV));
		Work.Uv.resize(2 * static_cast<size_t>(NumV));
		Work.Origin.resize(NumV);
		Work.Corners.resize(3 * static_cast<size_t>(NumF));

		for (int32 Vert = 0; Vert < NumV; ++Vert)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Work.Rest[3 * static_cast<size_t>(Vert) + k] = Mesh.VRest(Vert, k);
			}

			for (int32 k = 0; k < 2; ++k)
			{
				Work.Uv[2 * static_cast<size_t>(Vert) + k] = Mesh.V(Vert, k);
			}

			Work.Origin[Vert] = Mesh.Origin(Vert);
		}

		for (int32 Tri = 0; Tri < NumF; ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Work.Corners[3 * static_cast<size_t>(Tri) + k] = Mesh.F(Tri, k);
			}
		}

		return Work;
	}

	void FromSplitMesh(const FPlaneSplitMesh& Work, FMesh& Mesh)
	{
		const int32 NumV = Work.NumVerts();
		const int32 NumF = Work.NumFaces();
		Mesh.VRest.resize(NumV, 3);
		Mesh.V.resize(NumV, 2);
		Mesh.Origin.resize(NumV);
		Mesh.F.resize(NumF, 3);

		for (int32 Vert = 0; Vert < NumV; ++Vert)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Mesh.VRest(Vert, k) = Work.RestAt(Vert, k);
			}

			for (int32 k = 0; k < 2; ++k)
			{
				Mesh.V(Vert, k) = Work.UvAt(Vert, k);
			}

			Mesh.Origin(Vert) = Work.Origin[Vert];
		}

		for (int32 Tri = 0; Tri < NumF; ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Mesh.F(Tri, k) = Work.CornerAt(Tri, k);
			}
		}
	}

	FPatchRect PatchRectOf(int32 Axis, const Vec3& BoxLo, const Vec3& BoxHi)
	{
		FPatchRect Rect;
		for (int32 k = 0; k < 2; ++k)
		{
			Rect.Lo[k] = BoxLo((Axis + 1 + k) % 3);
			Rect.Hi[k] = BoxHi((Axis + 1 + k) % 3);
		}

		return Rect;
	}

	void SplitTrianglesAlongPlanePatch(FPlaneSplitMesh& Work, FFieldTopology& Topology, int32 Axis, double PlaneVal,
	                                   const std::vector<FPatchRect>& Rects, double Eps, double SnapEps,
	                                   std::set<int32>* OutOnPlaneVerts,
	                                   const std::set<int32>* HandoverVerts,
	                                   double HandoverSnapEps, bool bSnapOntoPlane)
	{
		const int32 OldVertCount = Work.NumVerts();

		FPlanePatchSplit Split{Work};
		Split.TransverseU = (Axis + 1) % 3;
		Split.TransverseV = (Axis + 2) % 3;
		Split.Rects = Rects;
		Split.Eps = Eps;
		Split.BaseVertCount = OldVertCount;

		Split.SignedDist.resize(OldVertCount);
		for (int32 Vert = 0; Vert < OldVertCount; ++Vert)
		{
			const double Dist = Work.RestAt(Vert, Axis) - PlaneVal;
			Split.SignedDist(Vert) = (std::abs(Dist) < SnapEps) ? 0.0 : Dist;
		}

		// The handover vertices snap with their own, wider tolerance
		if (HandoverVerts && HandoverSnapEps > SnapEps)
		{
			for (int32 Vert : *HandoverVerts)
			{
				if (Vert >= 0 && Vert < OldVertCount)
				{
					const double Dist = Work.RestAt(Vert, Axis) - PlaneVal;
					Split.SignedDist(Vert) = (std::abs(Dist) < HandoverSnapEps) ? 0.0 : Dist;
				}
			}
		}

		// Snapped vertices inside the patch land exactly on the plane, so their edges read as on-face
		if (bSnapOntoPlane)
		{
			for (int32 Vert = 0; Vert < OldVertCount; ++Vert)
			{
				const double CoordU = Work.RestAt(Vert, Split.TransverseU);
				const double CoordV = Work.RestAt(Vert, Split.TransverseV);
				if (Split.SignedDist(Vert) == 0.0 && Split.Overlaps(CoordU, CoordU, CoordV, CoordV))
				{
					Work.Rest[3 * static_cast<size_t>(Vert) + Axis] = PlaneVal;
				}
			}
		}

		// Only a triangle with corners strictly on both sides has an edge the plane crosses
		const int32 NumFaces = Work.NumFaces();
		std::vector<int32> Crossing;
		for (int32 Tri = 0; Tri < NumFaces; ++Tri)
		{
			const double D0 = Split.SignedDist(Work.CornerAt(Tri, 0));
			const double D1 = Split.SignedDist(Work.CornerAt(Tri, 1));
			const double D2 = Split.SignedDist(Work.CornerAt(Tri, 2));
			const bool bNegative = D0 < 0.0 || D1 < 0.0 || D2 < 0.0;
			const bool bPositive = D0 > 0.0 || D1 > 0.0 || D2 > 0.0;
			if (bNegative && bPositive)
			{
				Crossing.push_back(Tri);
			}
		}

		for (int32 Tri : Crossing)
		{
			const int32 Corner[3] = {Work.CornerAt(Tri, 0), Work.CornerAt(Tri, 1), Work.CornerAt(Tri, 2)};
			double ChordU[2];
			double ChordV[2];
			uint64 CrossEdge[2];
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
					ChordU[NumPts] = Work.RestAt(U, Split.TransverseU) + T * (Work.RestAt(W, Split.TransverseU) - Work.RestAt(U, Split.TransverseU));
					ChordV[NumPts] = Work.RestAt(U, Split.TransverseV) + T * (Work.RestAt(W, Split.TransverseV) - Work.RestAt(U, Split.TransverseV));

					CrossEdge[NumCrossEdges] = PackUndirectedEdge(U, W);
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
						ChordU[NumPts] = Work.RestAt(Corner[i], Split.TransverseU);
						ChordV[NumPts] = Work.RestAt(Corner[i], Split.TransverseV);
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

			if (Split.Overlaps(LoU, HiU, LoV, HiV))
			{
				for (int32 e = 0; e < NumCrossEdges; ++e)
				{
					Split.ForcedEdges.insert(CrossEdge[e]);
				}
			}
		}

		std::vector<FPlaneSplitFace> SplitFaces;
		for (int32 Tri : Crossing)
		{
			const int32 Corner[3] = {Work.CornerAt(Tri, 0), Work.CornerAt(Tri, 1), Work.CornerAt(Tri, 2)};

			FPlaneSplitFace Face;
			Face.Tri = Tri;
			for (int32 i = 0; i < 3; ++i)
			{
				Face.Point[i] = SteinerPointOnEdge(Split, Corner[i], Corner[(i + 1) % 3]);
				if (Face.Point[i] >= 0)
				{
					++Face.SplitCount;
				}
			}

			// A plane cannot cross all three edges; such a triangle stays as it is
			if (Face.SplitCount == 1 || Face.SplitCount == 2)
			{
				SplitFaces.push_back(Face);
			}
		}

		if (!SplitFaces.empty())
		{
			for (size_t i = 0; i < Split.NewRest.size(); ++i)
			{
				Work.Rest.insert(Work.Rest.end(), Split.NewRest[i].begin(), Split.NewRest[i].end());
				Work.Uv.insert(Work.Uv.end(), Split.NewUv[i].begin(), Split.NewUv[i].end());
				Work.Origin.push_back(Split.NewOrigin[i]);
			}

			// Each split triangle expands in place: two faces for one Steiner point, three for two
			size_t NewCornerCount = Work.Corners.size();
			for (const FPlaneSplitFace& Face : SplitFaces)
			{
				NewCornerCount += 3 * static_cast<size_t>(Face.SplitCount);
			}

			std::vector<int32> NewCorners;
			NewCorners.reserve(NewCornerCount);
			int32 Copied = 0;
			for (const FPlaneSplitFace& Face : SplitFaces)
			{
				const int32 Tri = Face.Tri;
				NewCorners.insert(
					NewCorners.end(),
					Work.Corners.begin() + 3 * static_cast<size_t>(Copied),
					Work.Corners.begin() + 3 * static_cast<size_t>(Tri)
				);
				Copied = Tri + 1;

				const int32 Corner[3] = {Work.CornerAt(Tri, 0), Work.CornerAt(Tri, 1), Work.CornerAt(Tri, 2)};
				const int32* Point = Face.Point;

				if (Face.SplitCount == 1)
				{
					// Only one crossing is inside the patch: fan from it to the opposite vertex. This is also
					// the case where a vertex sits exactly on the plane and the far edge crosses.
					const int32 Edge = (Point[0] >= 0) ? 0 : ((Point[1] >= 0) ? 1 : 2);
					const int32 A = Corner[Edge];
					const int32 B = Corner[(Edge + 1) % 3];
					const int32 Opposite = Corner[(Edge + 2) % 3];

					NewCorners.insert(NewCorners.end(), {A, Point[Edge], Opposite, Point[Edge], B, Opposite});
				}
				else
				{
					// Two crossings: they share the isolated vertex -> the usual 3-way split.
					const int32 Missing = (Point[0] < 0) ? 0 : ((Point[1] < 0) ? 1 : 2);
					const int32 Isolated = (Missing + 2) % 3;

					const int32 A = Corner[Isolated];
					const int32 B = Corner[(Isolated + 1) % 3];
					const int32 D = Corner[(Isolated + 2) % 3];
					const int32 PointAB = Point[Isolated];
					const int32 PointAD = Point[(Isolated + 2) % 3];

					NewCorners.insert(NewCorners.end(), {A, PointAB, PointAD, PointAB, B, D, PointAB, D, PointAD});
				}
			}

			NewCorners.insert(NewCorners.end(), Work.Corners.begin() + 3 * static_cast<size_t>(Copied), Work.Corners.end());

			Work.Corners.swap(NewCorners);
		}

		if (!Topology.VoxOverrides().empty())
		{
			for (const auto& [Edge, Point] : Split.EdgePoint)
			{
				if (Point < 0)
				{
					continue;
				}

				const auto EndU = Topology.VoxOverrides().find(UnpackEdgeLo(Edge));
				const auto EndW = Topology.VoxOverrides().find(UnpackEdgeHi(Edge));
				if (EndU != Topology.VoxOverrides().end() && EndW != Topology.VoxOverrides().end())
				{
					// Both endpoints are same-side lips
					const std::array<int32, 3> Cell = EndU->second;
					Topology.SetVoxOverride(Point, Cell);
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

	void SplitTrianglesAlongPlanePatch(FPlaneSplitMesh& Work, FFieldTopology& Topology, int32 Axis, double PlaneVal,
	                                   const Vec3& BoxLo, const Vec3& BoxHi, double Eps, double SnapEps,
	                                   std::set<int32>* OutOnPlaneVerts,
	                                   const std::set<int32>* HandoverVerts,
	                                   double HandoverSnapEps)
	{
		SplitTrianglesAlongPlanePatch(
			Work,
			Topology,
			Axis,
			PlaneVal,
			{PatchRectOf(Axis, BoxLo, BoxHi)},
			Eps,
			SnapEps,
			OutOnPlaneVerts,
			HandoverVerts,
			HandoverSnapEps
		);
	}

	void SplitTrianglesAlongPlanePatch(FChart& Chart, int32 Axis, double PlaneVal,
	                                   const std::vector<FPatchRect>& Rects, double Eps, double SnapEps, bool bSnapOntoPlane)
	{
		FPlaneSplitMesh Work = ToSplitMesh(Chart.Mesh);
		SplitTrianglesAlongPlanePatch(
			Work,
			Chart.Topology,
			Axis,
			PlaneVal,
			Rects,
			Eps,
			SnapEps,
			nullptr,
			nullptr,
			0.0,
			bSnapOntoPlane
		);
		FromSplitMesh(Work, Chart.Mesh);
	}

	void SplitTrianglesAlongPlanePatch(FChart& Chart, int32 Axis, double PlaneVal,
	                                   const Vec3& BoxLo, const Vec3& BoxHi, double Eps, double SnapEps,
	                                   std::set<int32>* OutOnPlaneVerts,
	                                   const std::set<int32>* HandoverVerts,
	                                   double HandoverSnapEps)
	{
		FPlaneSplitMesh Work = ToSplitMesh(Chart.Mesh);
		SplitTrianglesAlongPlanePatch(
			Work,
			Chart.Topology,
			Axis,
			PlaneVal,
			BoxLo,
			BoxHi,
			Eps,
			SnapEps,
			OutOnPlaneVerts,
			HandoverVerts,
			HandoverSnapEps
		);
		FromSplitMesh(Work, Chart.Mesh);
	}
}
