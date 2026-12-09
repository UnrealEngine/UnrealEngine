// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"

#include "HAL/Platform.h"

#include <array>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	struct FChart;
	struct FMesh;
	class FFieldTopology;

	inline constexpr double GPatchBoxEpsFrac = 1e-7;
	inline constexpr double GConformSnapFrac = 0.01;
	inline constexpr double GHandoverEpsFrac = 0.15;

	struct FPlaneSplitMesh
	{
		int32 NumVerts() const { return static_cast<int32>(Origin.size()); }

		int32 NumFaces() const { return static_cast<int32>(Corners.size() / 3); }

		double RestAt(int32 Vert, int32 Axis) const { return Rest[3 * static_cast<size_t>(Vert) + Axis]; }

		double UvAt(int32 Vert, int32 Axis) const { return Uv[2 * static_cast<size_t>(Vert) + Axis]; }

		int32 CornerAt(int32 Tri, int32 Corner) const { return Corners[3 * static_cast<size_t>(Tri) + Corner]; }

		/** Rest positions, three per vertex */
		std::vector<double> Rest;

		/** UVs, two per vertex */
		std::vector<double> Uv;

		/** Origin id per vertex */
		std::vector<int32> Origin;

		/** Triangle corners, three per face */
		std::vector<int32> Corners;
	};

	struct FPatchRect
	{
		/** Lower corner on the two transverse axes */
		double Lo[2] = {0.0, 0.0};

		/** Upper corner on the two transverse axes */
		double Hi[2] = {0.0, 0.0};
	};

	struct FPlanePatchSplit
	{
		bool Overlaps(double LoU, double HiU, double LoV, double HiV) const
		{
			for (const FPatchRect& Rect : Rects)
			{
				if (HiU >= Rect.Lo[0] - Eps && LoU <= Rect.Hi[0] + Eps && HiV >= Rect.Lo[1] - Eps && LoV <= Rect.Hi[1] + Eps)
				{
					return true;
				}
			}

			return false;
		}

		/** The mesh being split */
		const FPlaneSplitMesh& Mesh;

		/** Signed distance to the plane per vertex (snapped to 0 within Eps) */
		VecX SignedDist;

		/** The two transverse axes */
		int32 TransverseU = 0;
		int32 TransverseV = 0;

		/** Patch rectangles on the plane */
		std::vector<FPatchRect> Rects;

		/** Patch-box tolerance */
		double Eps = 0.0;

		/** Vertex count before the split, the id of the first Steiner point */
		int32 BaseVertCount = 0;

		/** Rest positions of the Steiner points */
		std::vector<std::array<double, 3>> NewRest;

		/** UVs of the Steiner points */
		std::vector<std::array<double, 2>> NewUv;

		/** Origin ids of the Steiner points */
		std::vector<int32> NewOrigin;

		/** Packed undirected edge -> -1 = not split; >= 0 = the Steiner vertex on it */
		std::unordered_map<uint64, int32> EdgePoint;

		/** Packed undirected edges whose crossing must be accepted REGARDLESS of the box test */
		std::unordered_set<uint64> ForcedEdges;
	};

	struct FPlaneSplitFace
	{
		/** The triangle being split */
		int32 Tri = -1;

		/** Steiner point on edge i = (corner i, corner i+1), -1 where the edge is not split */
		int32 Point[3] = {-1, -1, -1};

		/** Number of split edges, one or two */
		int32 SplitCount = 0;
	};

	int32 SteinerPointOnEdge(FPlanePatchSplit& Split, int32 U, int32 W);

	FPlaneSplitMesh ToSplitMesh(const FMesh& Mesh);

	void FromSplitMesh(const FPlaneSplitMesh& Work, FMesh& Mesh);

	FPatchRect PatchRectOf(int32 Axis, const Vec3& BoxLo, const Vec3& BoxHi);

	void SplitTrianglesAlongPlanePatch(FPlaneSplitMesh& Work, FFieldTopology& Topology, int32 Axis, double PlaneVal,
	                                   const std::vector<FPatchRect>& Rects, double Eps, double SnapEps,
	                                   std::set<int32>* OutOnPlaneVerts = nullptr,
	                                   const std::set<int32>* HandoverVerts = nullptr,
	                                   double HandoverSnapEps = 0.0, bool bSnapOntoPlane = false);

	void SplitTrianglesAlongPlanePatch(FPlaneSplitMesh& Work, FFieldTopology& Topology, int32 Axis, double PlaneVal,
	                                   const Vec3& BoxLo, const Vec3& BoxHi, double Eps, double SnapEps,
	                                   std::set<int32>* OutOnPlaneVerts = nullptr,
	                                   const std::set<int32>* HandoverVerts = nullptr,
	                                   double HandoverSnapEps = 0.0);

	void SplitTrianglesAlongPlanePatch(FChart& Chart, int32 Axis, double PlaneVal,
	                                   const std::vector<FPatchRect>& Rects, double Eps, double SnapEps, bool bSnapOntoPlane);

	void SplitTrianglesAlongPlanePatch(FChart& Chart, int32 Axis, double PlaneVal,
	                                   const Vec3& BoxLo, const Vec3& BoxHi, double Eps, double SnapEps,
	                                   std::set<int32>* OutOnPlaneVerts = nullptr,
	                                   const std::set<int32>* HandoverVerts = nullptr,
	                                   double HandoverSnapEps = 0.0);
}
