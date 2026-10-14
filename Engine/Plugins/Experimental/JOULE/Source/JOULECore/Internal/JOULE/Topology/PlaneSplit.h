// Copyright Epic Games, Inc. All Rights Reserved.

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

	void SplitTrianglesAlongPlanePatch(FChart& Chart, int32 Axis, double PlaneVal,
	                                   const Vec3& BoxLo, const Vec3& BoxHi, double Eps, double SnapEps,
	                                   std::set<int32>* OutOnPlaneVerts = nullptr,
	                                   const std::set<int32>* HandoverVerts = nullptr,
	                                   double HandoverSnapEps = 0.0);
}
