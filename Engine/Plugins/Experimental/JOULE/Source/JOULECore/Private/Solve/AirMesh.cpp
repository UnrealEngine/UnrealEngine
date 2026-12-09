// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Solve/AirMesh.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Topology/CDTriangulation.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Topology/Winding.h"
#include "JOULE/Core/JouleConfig.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

THIRD_PARTY_INCLUDES_START
#include "JOULECore/Private/ThirdParty/earcut.hpp"
THIRD_PARTY_INCLUDES_END

#include <Eigen/Dense>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <unordered_set>
#include <vector>

static constexpr double GFoldAreaTolFrac = 1e-7;
static constexpr double GSnapFrac = 0.45;
static constexpr double GPi = 3.14159265358979323846;
static constexpr double GCdtMinAngleDeg = 24.0;
static constexpr int32  GCdtMaxPoints   = 8000;
static constexpr int32  GCdtMaxRounds   = 80;
static constexpr double GBoxMarginFrac = 0.5;
static constexpr double GBoxSegDiv     = 6.0;
static constexpr int32  GBoxSegsMin    = 1;
static constexpr int32  GBoxSegsMax    = 16;
static constexpr double GMinExtent = 1e-9;
static constexpr double GPinchEdgeFrac = 1e-3;
static constexpr double GNoEdgeLen     = 1e300;
static constexpr double GNoEdgeLenTest = 1e299;

static double SignedArea(const std::vector<JOULE::FPoint>& Points)
{
	double Area = 0.0;
	const int32 Num = static_cast<int32>(Points.size());
	for (int32 i = 0; i < Num; ++i)
	{
		const JOULE::FPoint& P = Points[i];
		const JOULE::FPoint& Q = Points[(i + 1) % Num];
		Area += P[0] * Q[1] - Q[0] * P[1];
	}

	return 0.5 * Area;
}

bool JOULE::AirInjective(const FMesh& Air)
{
	const int32 FaceCount = Air.NumFaces();
	if (FaceCount == 0)
	{
		return true;
	}

	std::vector<double> DoubleArea(FaceCount);
	std::vector<double> Magnitude(FaceCount);

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const Eigen::RowVector2d A = Air.V.row(Air.F(Tri, 0));
		const Eigen::RowVector2d B = Air.V.row(Air.F(Tri, 1));
		const Eigen::RowVector2d C = Air.V.row(Air.F(Tri, 2));
		DoubleArea[Tri] = (B(0) - A(0)) * (C(1) - A(1)) - (B(1) - A(1)) * (C(0) - A(0));
		Magnitude[Tri] = std::abs(DoubleArea[Tri]);
	}

	std::nth_element(Magnitude.begin(), Magnitude.begin() + FaceCount / 2, Magnitude.end());
	const double Tol = GFoldAreaTolFrac * (Magnitude[FaceCount / 2] + Geometry::GTinyDenom);

	// Any folds?
	for (double Area : DoubleArea)
	{
		if (Area <= -Tol)
		{
			return false;
		}
	}

	return true;
}

struct FBadTri
{
	/** The minimum angle that condemned it, in radians */
	double Angle;

	/** Its three vertex ids */
	std::array<int32, 3> Tri;
};

static bool BadTriLess(const FBadTri& A, const FBadTri& B)
{
	return A.Angle < B.Angle;
}

static void CdtRefine(std::vector<JOULE::FPoint>& Verts, std::vector<std::array<int32, 3>>& Faces,
                      const std::unordered_set<int64>& Constrained, double MinEdgeLen,
                      double MinAngleDeg = GCdtMinAngleDeg, int32 MaxPoints = GCdtMaxPoints, int32 MaxRounds = GCdtMaxRounds)
{
	JOULE::FCdtMesh Cdt{Verts, Constrained};
	
	for (const std::array<int32, 3>& Face : Faces)
	{
		Cdt.AddTri(Face[0], Face[1], Face[2]);
	}

	// Legalize
	{
		std::vector<JOULE::FEdge> Stack;
		for (const auto& EdgeApex : Cdt.Apex)
		{
			Stack.push_back({static_cast<int32>(EdgeApex.first >> 32), static_cast<int32>(static_cast<uint32>(EdgeApex.first))});
		}
		
		Cdt.Legalize(Stack);
	}

	const double MinAngleRad = MinAngleDeg * GPi / 180.0;

	// Snap-grid spacing for insertion-point dedup (grading / termination)
	const double Snap = GSnapFrac * MinEdgeLen;

	std::unordered_set<int64> Occupied;
	for (const JOULE::FPoint& P : Verts)
	{
		Occupied.insert(JOULE::EdgeKey(static_cast<int32>(std::floor(P[0] / Snap)), static_cast<int32>(std::floor(P[1] / Snap))));
	}

	for (int32 Round = 0; Round < MaxRounds && static_cast<int32>(Verts.size()) < MaxPoints; ++Round)
	{
		const std::vector<std::array<int32, 3>> Tris = Cdt.UniqueTris();
		std::vector<FBadTri> Bad;
		for (const std::array<int32, 3>& Tri : Tris)
		{
			const double Angle = Cdt.MinAngle(Tri[0], Tri[1], Tri[2]);
			if (Angle < MinAngleRad)
			{
				Bad.push_back({Angle, Tri});
			}
		}

		if (Bad.empty())
		{
			break;
		}

		std::sort(Bad.begin(), Bad.end(), BadTriLess);

		int32 AddedCount = 0;
		for (const FBadTri& BadTri : Bad)
		{
			if (static_cast<int32>(Verts.size()) >= MaxPoints)
			{
				break;
			}

			const int32 A = BadTri.Tri[0];
			const int32 B = BadTri.Tri[1];
			const int32 C = BadTri.Tri[2];
			if (Cdt.ApexOf(A, B) != C)
			{
				continue;
			}

			double CenterX;
			double CenterY;
			if (!Cdt.Circumcenter(A, B, C, CenterX, CenterY))
			{
				continue;
			}

			const int64 Cell = JOULE::EdgeKey(static_cast<int32>(std::floor(CenterX / Snap)), static_cast<int32>(std::floor(CenterY / Snap)));
			if (Occupied.count(Cell))
			{
				continue;
			}

			const std::array<int32, 3> Containing = Cdt.Locate(CenterX, CenterY, A, B, C);
			if (Containing[0] < 0)
			{
				continue;
			}

			const int32 NewVert = static_cast<int32>(Verts.size());
			Verts.push_back({CenterX, CenterY});
			Occupied.insert(Cell);
			Cdt.RemoveTri(Containing[0], Containing[1], Containing[2]);
			Cdt.AddTri(Containing[0], Containing[1], NewVert);
			Cdt.AddTri(Containing[1], Containing[2], NewVert);
			Cdt.AddTri(Containing[2], Containing[0], NewVert);
			std::vector<JOULE::FEdge> Stack = {{Containing[0], Containing[1]}, {Containing[1], Containing[2]}, {Containing[2], Containing[0]}};
			Cdt.Legalize(Stack);
			++AddedCount;
		}

		if (AddedCount == 0)
		{
			break;
		}
	}

	Faces = Cdt.UniqueTris();
}

static std::vector<JOULE::FPoint> BuildOuterBox(const JOULE::FMesh& Mesh)
{
	const double MinU    = Mesh.V.col(0).minCoeff();
	const double MaxU    = Mesh.V.col(0).maxCoeff();
	const double MinV    = Mesh.V.col(1).minCoeff();
	const double MaxV    = Mesh.V.col(1).maxCoeff();
	const double Extent  = std::max({MaxU - MinU, MaxV - MinV, GMinExtent});
	const double Margin  = GBoxMarginFrac * Extent;
	const double SegLen  = Extent / GBoxSegDiv;
	const double BoxMinX = MinU - Margin;
	const double BoxMaxX = MaxU + Margin;
	const double BoxMinY = MinV - Margin;
	const double BoxMaxY = MaxV + Margin;
	const int32 SegsX = std::clamp(static_cast<int32>(std::ceil((BoxMaxX - BoxMinX) / SegLen)), GBoxSegsMin, GBoxSegsMax);
	const int32 SegsY = std::clamp(static_cast<int32>(std::ceil((BoxMaxY - BoxMinY) / SegLen)), GBoxSegsMin, GBoxSegsMax);

	std::vector<JOULE::FPoint> Box;
	
	for (int32 i = 0; i < SegsX; ++i)
	{
		Box.push_back({BoxMinX + i * (BoxMaxX - BoxMinX) / SegsX, BoxMinY});
	}
	
	for (int32 i = 0; i < SegsY; ++i)
	{
		Box.push_back({BoxMaxX, BoxMinY + i * (BoxMaxY - BoxMinY) / SegsY});
	}
	
	for (int32 i = 0; i < SegsX; ++i)
	{
		Box.push_back({BoxMaxX - i * (BoxMaxX - BoxMinX) / SegsX, BoxMaxY});
	}
	
	for (int32 i = 0; i < SegsY; ++i)
	{
		Box.push_back({BoxMinX, BoxMaxY - i * (BoxMaxY - BoxMinY) / SegsY});
	}

	if (SignedArea(Box) < 0)
	{
		std::reverse(Box.begin(), Box.end());
	}

	return Box;
}

static JOULE::FAirMesh AssembleAirMesh(
	const std::vector<JOULE::FPoint>& Verts, 
	const std::vector<std::array<int32, 3>>& Faces,
	const std::vector<int32>& LocalToGlobal, int32 BoxVertCount, double Eps)
{
	const int32 VertCount = static_cast<int32>(Verts.size());
	JOULE::FAirMesh Out;
	JOULE::FMesh& Air = Out.Air;

	Air.VRest.resize(VertCount, 3);
	Air.V.resize(VertCount, 2);
	for (int32 i = 0; i < VertCount; ++i)
	{
		Air.VRest.row(i) << Verts[i][0], Verts[i][1], 0.0;
		Air.V.row(i) << Verts[i][0], Verts[i][1];
	}

	Air.F.resize(static_cast<int32>(Faces.size()), 3);
	for (size_t i = 0; i < Faces.size(); ++i)
	{
		Air.F.row(i) << Faces[i][0], Faces[i][1], Faces[i][2];
	}

	Air.Origin.resize(VertCount);
	for (int32 i = 0; i < VertCount; ++i)
	{
		Air.Origin(i) = i;
	}

	Air.ComputeFeaturesEps(Eps);

	Out.LocalToGlobal.resize(VertCount);
	for (int32 i = 0; i < VertCount; ++i)
	{
		Out.LocalToGlobal(i) = LocalToGlobal[i];
	}

	Out.BoxLocal.resize(BoxVertCount);
	for (int32 i = 0; i < BoxVertCount; ++i)
	{
		Out.BoxLocal[i] = i;
	}

	return Out;
}

static double LoopArea(const JOULE::FMesh& Mesh, const std::vector<int32>& Loop)
{
	std::vector<JOULE::FPoint> Points(Loop.size());
	for (size_t i = 0; i < Loop.size(); ++i)
	{
		Points[i] = {Mesh.V(Loop[i], 0), Mesh.V(Loop[i], 1)};
	}

	return std::abs(SignedArea(Points));
}

/** The outer loop encloses every hole, so it spans the most uv area */
static const std::vector<int32>* GetOuterBoundaryLoop(const JOULE::FMesh& Mesh, const std::vector<JOULE::FBoundaryLoop>& Loops)
{
	const std::vector<int32>* Outer = &Loops[0].Verts;
	double OuterArea = LoopArea(Mesh, *Outer);
	for (const JOULE::FBoundaryLoop& Loop : Loops)
	{
		const double Area = LoopArea(Mesh, Loop.Verts);
		if (Area > OuterArea)
		{
			Outer = &Loop.Verts;
			OuterArea = Area;
		}
	}

	return Outer;
}

std::optional<JOULE::FAirMesh> JOULE::BuildAirMesh(const FBuildContext& Ctx, const FMesh& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BuildAirMesh);

	// Must have at least one loop
	const std::vector<FBoundaryLoop> Loops = BoundaryLoops(Mesh);
	if (Loops.empty())
	{
		return std::nullopt;
	}

	// A hole picked as the outer loop leaves the real boundary unguarded and the chart free to fold over itself
	const std::vector<int32>* OuterLoop = GetOuterBoundaryLoop(Mesh, Loops);
	std::vector<int32> Boundary = *OuterLoop;
	const int32 BoundaryCount = static_cast<int32>(Boundary.size());

	// Build the pinned outer box boundary, the scaffold will build against this
	std::vector<FPoint> Box = BuildOuterBox(Mesh);
	const int32 BoxCount = static_cast<int32>(Box.size());

	// The mesh boundary points in UV space
	std::vector<FPoint> BoundaryPoints(BoundaryCount);
	for (int32 i = 0; i < BoundaryCount; ++i)
	{
		BoundaryPoints[i] = {Mesh.V(Boundary[i], 0), Mesh.V(Boundary[i], 1)};
	}

	// The hole must wind opposite to the box (CW)
	if (SignedArea(BoundaryPoints) > 0)
	{
		std::reverse(Boundary.begin(), Boundary.end());
		std::reverse(BoundaryPoints.begin(), BoundaryPoints.end());
	}

	// Compute the boundary edge lengths
	std::vector<double> BoundaryEdgeLens(BoundaryCount);
	for (int32 i = 0; i < BoundaryCount; ++i)
	{
		const FPoint P = BoundaryPoints[i];
		const FPoint Q = BoundaryPoints[(i + 1) % BoundaryCount];
		BoundaryEdgeLens[i] = std::sqrt((P[0] - Q[0]) * (P[0] - Q[0]) + (P[1] - Q[1]) * (P[1] - Q[1]));
	}

	// Sort them
	std::vector<double> SortedLens = BoundaryEdgeLens;
	std::sort(SortedLens.begin(), SortedLens.end());

	const double Median = SortedLens[BoundaryCount / 2];

	double MinEdgeLen = GNoEdgeLen;
	for (double Len : BoundaryEdgeLens)
	{
		if (Len > GPinchEdgeFrac * Median && Len < MinEdgeLen)
		{
			MinEdgeLen = Len;
		}
	}

	if (MinEdgeLen > GNoEdgeLenTest)
	{
		for (double Len : BoundaryEdgeLens)
		{
			MinEdgeLen = std::min(MinEdgeLen, Len);
		}
	}

	const double Eps = MinEdgeLen * MinEdgeLen / 4.0;

	const std::vector<std::vector<FPoint>> Polygon = {Box, BoundaryPoints};
	const std::vector<uint32> EarcutIndices = mapbox::earcut<uint32>(Polygon);

	if (EarcutIndices.empty())
	{
		return std::nullopt;
	}

	const int32 BaseVertCount = BoxCount + BoundaryCount;
	const int32 BaseTriCount  = static_cast<int32>(EarcutIndices.size() / 3);

	std::vector<FPoint> Verts;
	Verts.reserve(BaseVertCount);
	for (int32 i = 0; i < BaseVertCount; ++i)
	{
		Verts.push_back(i < BoxCount ? Box[i] : BoundaryPoints[i - BoxCount]);
	}

	std::vector<std::array<int32, 3>> Faces;
	Faces.reserve(BaseTriCount);
	
	for (int32 Tri = 0; Tri < BaseTriCount; ++Tri)
	{
		Faces.push_back({
			static_cast<int32>(EarcutIndices[3 * Tri]),
			static_cast<int32>(EarcutIndices[3 * Tri + 1]),
			static_cast<int32>(EarcutIndices[3 * Tri + 2])
		});
	}

	OrientFacesCcw(Verts, Faces);

	std::unordered_set<int64> Constrained;
	for (int32 i = 0; i < BoxCount; ++i)
	{
		Constrained.insert(UndirEdgeKey(i, (i + 1) % BoxCount));
	}

	for (int32 i = 0; i < BoundaryCount; ++i)
	{
		Constrained.insert(UndirEdgeKey(BoxCount + i, BoxCount + (i + 1) % BoundaryCount));
	}

	CdtRefine(Verts, Faces, Constrained, MinEdgeLen, Ctx.Config.AirMesh.MinAngle, Ctx.Config.AirMesh.MaxPts);

	if (Faces.empty())
	{
		return std::nullopt;
	}

	OrientFacesCcw(Verts, Faces);

	const int32 VertCount = static_cast<int32>(Verts.size());

	const int32 SteinerCount = VertCount - BoxCount - BoundaryCount;

	std::vector<int32> LocalToGlobal(VertCount);
	
	for (int32 i = 0; i < BoxCount; ++i)
	{
		LocalToGlobal[i] = Mesh.NumVerts() + i;
	}

	for (int32 i = 0; i < BoundaryCount; ++i)
	{
		LocalToGlobal[BoxCount + i] = Boundary[i];
	}

	for (int32 i = 0; i < SteinerCount; ++i)
	{
		LocalToGlobal[BoxCount + BoundaryCount + i] = Mesh.NumVerts() + BoxCount + i;
	}

	// Every other loop is a hole of the chart, filled with air of its own
	int32 NextGlobal = Mesh.NumVerts() + BoxCount + SteinerCount;
	for (const FBoundaryLoop& Loop : Loops)
	{
		if (&Loop.Verts == OuterLoop)
		{
			continue;
		}

		std::vector<int32> Hole = Loop.Verts;
		const int32 HoleCount = static_cast<int32>(Hole.size());
		std::vector<FPoint> HoleVerts(HoleCount);
		for (int32 i = 0; i < HoleCount; ++i)
		{
			HoleVerts[i] = {Mesh.V(Hole[i], 0), Mesh.V(Hole[i], 1)};
		}

		if (SignedArea(HoleVerts) < 0)
		{
			std::reverse(Hole.begin(), Hole.end());
			std::reverse(HoleVerts.begin(), HoleVerts.end());
		}

		const std::vector<std::vector<FPoint>> HolePolygon = {HoleVerts};
		const std::vector<uint32> HoleIndices = mapbox::earcut<uint32>(HolePolygon);
		if (HoleIndices.empty())
		{
			return std::nullopt;
		}

		std::vector<std::array<int32, 3>> HoleFaces;
		for (size_t Tri = 0; Tri + 2 < HoleIndices.size(); Tri += 3)
		{
			HoleFaces.push_back({static_cast<int32>(HoleIndices[Tri]), static_cast<int32>(HoleIndices[Tri + 1]), static_cast<int32>(HoleIndices[Tri + 2])});
		}

		OrientFacesCcw(HoleVerts, HoleFaces);

		std::unordered_set<int64> HoleConstrained;
		for (int32 i = 0; i < HoleCount; ++i)
		{
			HoleConstrained.insert(UndirEdgeKey(i, (i + 1) % HoleCount));
		}

		CdtRefine(HoleVerts, HoleFaces, HoleConstrained, MinEdgeLen, Ctx.Config.AirMesh.MinAngle, Ctx.Config.AirMesh.MaxPts);
		if (HoleFaces.empty())
		{
			return std::nullopt;
		}

		OrientFacesCcw(HoleVerts, HoleFaces);

		const int32 Offset = static_cast<int32>(Verts.size());
		for (int32 i = 0; i < static_cast<int32>(HoleVerts.size()); ++i)
		{
			Verts.push_back(HoleVerts[i]);
			LocalToGlobal.push_back(i < HoleCount ? Hole[i] : NextGlobal++);
		}

		for (const std::array<int32, 3>& Face : HoleFaces)
		{
			Faces.push_back({Face[0] + Offset, Face[1] + Offset, Face[2] + Offset});
		}
	}

	return AssembleAirMesh(Verts, Faces, LocalToGlobal, BoxCount, Eps);
}
