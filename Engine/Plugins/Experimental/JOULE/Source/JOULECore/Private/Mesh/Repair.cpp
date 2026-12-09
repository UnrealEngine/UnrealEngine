// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Mesh/Repair.h"

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshHealth.h"

#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <map>
#include <vector>

static constexpr double GDegenerateStiffness = 1e300;
static constexpr int32 GDiagListMax = 8;

static double NowSeconds()
{
	static const std::chrono::steady_clock::time_point Start = std::chrono::steady_clock::now();
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - Start).count();
}

struct FRepairEdgeSlot
{
	/** Packed undirected edge key */
	uint64 Key = 0;

	/** 3 * Tri + k */
	int32 Slot = -1;

	/** Lexicographic (Key, Slot) order */
	friend bool operator<(const FRepairEdgeSlot& A, const FRepairEdgeSlot& B)
	{
		return A.Key != B.Key ? A.Key < B.Key : A.Slot < B.Slot;
	}
};

static void LogPinchVerts(const JOULE::FMesh& Mesh, const std::vector<int32>& Pinches, std::map<int32, int32>& BDeg)
{
	const int32 ShowP = std::min<int32>(static_cast<int32>(Pinches.size()), GDiagListMax);
	for (int32 i = 0; i < ShowP; ++i)
	{
		const int32 Vert = Pinches[i];
		JOULE_LOG(Display, Repair, "Pinch vert %d (boundary degree %d) @ (%.4f %.4f %.4f)", //-V510 
		         Vert, BDeg[Vert], Mesh.VRest(Vert, 0), Mesh.VRest(Vert, 1), Mesh.VRest(Vert, 2));
	}
}

static void LogNonManifoldEdges(const JOULE::FMesh& Mesh, const std::vector<JOULE::FNonManifoldEdge>& NmEdges)
{
	const int32 ShowE = std::min<int32>(static_cast<int32>(NmEdges.size()), GDiagListMax);
	for (int32 i = 0; i < ShowE; ++i)
	{
		const int32 VertU = NmEdges[i].U;
		const int32 VertV = NmEdges[i].V;
		JOULE_LOG(Display, Repair, "Nm edge (%d,%d) x%d faces @ (%.4f %.4f %.4f)-(%.4f %.4f %.4f)", //-V510 
		         VertU, VertV, NmEdges[i].IncidentFaces,
		         Mesh.VRest(VertU, 0), Mesh.VRest(VertU, 1), Mesh.VRest(VertU, 2),
		         Mesh.VRest(VertV, 0), Mesh.VRest(VertV, 1), Mesh.VRest(VertV, 2));
	}
}

static void LogIllConditionedTris(const JOULE::FMesh& Mesh, const std::vector<int32>& IllTris, const std::vector<double>& Stiffs)
{
	const int32 ShowI = std::min<int32>(static_cast<int32>(IllTris.size()), GDiagListMax);
	for (int32 i = 0; i < ShowI; ++i)
	{
		const int32 Tri = IllTris[i];
		const JOULE::Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0));
		const JOULE::Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1));
		const JOULE::Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2));
		const double Area = 0.5 * (B - A).cross(C - A).norm();
		const double MinEdge = std::min((B - A).norm(), std::min((C - B).norm(), (A - C).norm()));
		JOULE_LOG(Display, Repair, "Ill tri %d: stiffness %.2e area %.2e min-edge %.2e @ (%.4f %.4f %.4f)", //-V510 
		         Tri, Stiffs[Tri], Area, MinEdge, A(0), A(1), A(2));
	}
}

int32 JOULE::MakeManifold(FMesh& Mesh, FFieldTopology& Topology)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::MakeManifold);
	const double T0 = NowSeconds();
	const int32 NumV = Mesh.NumVerts();
	const int32 NumF = Mesh.NumFaces();

	if (NumV == 0 || NumF == 0)
	{
		return 0;
	}

	std::vector<FRepairEdgeSlot> EdgeSlots(static_cast<size_t>(NumF) * 3);
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			EdgeSlots[static_cast<size_t>(3) * Tri + k] = {PackUndirectedEdge(Mesh.F(Tri, k), Mesh.F(Tri, (k + 1) % 3)), 3 * Tri + k};
		}
	}

	std::sort(EdgeSlots.begin(), EdgeSlots.end());

	// Manifold slot -> the OTHER face on its edge
	std::vector<int32> PartnerFace(static_cast<size_t>(NumF) * 3, -1);
	{
		size_t i = 0;
		while (i < EdgeSlots.size())
		{
			size_t j = i;
			while (j < EdgeSlots.size() && EdgeSlots[j].Key == EdgeSlots[i].Key)
			{
				++j;
			}
			if (j - i == 2)
			{
				PartnerFace[EdgeSlots[i].Slot] = EdgeSlots[i + 1].Slot / 3;
				PartnerFace[EdgeSlots[i + 1].Slot] = EdgeSlots[i].Slot / 3;
			}
			i = j;
		}
	}

	// Vertex -> incident faces, CSR (counted prefix; no per-vertex allocations).
	std::vector<int32> VStart(NumV + 1, 0);
	std::vector<int32> VFaces(static_cast<size_t>(NumF) * 3);

	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			++VStart[Mesh.F(Tri, k) + 1];
		}
	}

	for (int32 Vert = 0; Vert < NumV; ++Vert)
	{
		VStart[Vert + 1] += VStart[Vert];
	}

	{
		std::vector<int32> Cursor(VStart.begin(), VStart.end() - 1);
		for (int32 Tri = 0; Tri < NumF; ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				VFaces[Cursor[Mesh.F(Tri, k)]++] = Tri;
			}
		}
	}

	// Per corner, the (possibly duplicated) vertex it will use; starts as the identity map.
	std::vector<std::array<int32, 3>> NewF(NumF);

	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			NewF[Tri][k] = Mesh.F(Tri, k);
		}
	}

	std::vector<int32> DupOf;
	std::vector<int32> Parent;
	std::vector<int32> FanMin;

	for (int32 Vert = 0; Vert < NumV; ++Vert)
	{
		const int32 Deg = VStart[Vert + 1] - VStart[Vert];
		if (Deg < 2)
		{
			continue;
		}

		const int32* Tris = &VFaces[VStart[Vert]];
		Parent.assign(Deg, 0);
		for (int32 i = 0; i < Deg; ++i)
		{
			Parent[i] = i;
		}

		const auto Find = [&](int32 Idx) -> int32
		{
			while (Parent[Idx] != Idx)
			{
				Parent[Idx] = Parent[Parent[Idx]];
				Idx = Parent[Idx];
			}
			return Idx;
		};

		for (int32 i = 0; i < Deg; ++i)
		{
			const int32 Tri = Tris[i];
			for (int32 k = 0; k < 3; ++k)
			{
				if (Mesh.F(Tri, k) != Vert && Mesh.F(Tri, (k + 1) % 3) != Vert)
				{
					continue;
				}

				const int32 Partner = PartnerFace[3 * Tri + k];
				if (Partner < 0)
				{
					// Non-manifold (>2 tris) or boundary (1 tri) edge: do NOT link across it
					continue;
				}

				for (int32 j = 0; j < Deg; ++j)
				{
					if (Tris[j] == Partner)
					{
						const int32 RootA = Find(i);
						const int32 RootB = Find(j);
						if (RootA != RootB)
						{
							Parent[RootA] = RootB;
						}
						break;
					}
				}
			}
		}

		// FanMin[root] = the fan's smallest face id (faces arrive in ascending order); one root => manifold.
		FanMin.assign(Deg, -1);
		int32 NumFans = 0;
		for (int32 i = 0; i < Deg; ++i)
		{
			const int32 Root = Find(i);
			if (FanMin[Root] < 0)
			{
				FanMin[Root] = Tris[i];
				++NumFans;
			}
		}

		if (NumFans <= 1)
		{
			// Manifold vertex
			continue;
		}

		// The fan containing the overall smallest face keeps v; the rest get duplicates in
		// ascending-min-face order.
		int32 KeepRoot = -1;
		for (int32 Pass = 0; Pass < NumFans; ++Pass)
		{
			int32 BestRoot = -1;
			for (int32 i = 0; i < Deg; ++i)
			{
				const int32 Root = Find(i);
				if (Root != i || Root == KeepRoot || FanMin[Root] < 0)
				{
					continue;
				}

				if (BestRoot < 0 || FanMin[Root] < FanMin[BestRoot])
				{
					BestRoot = Root;
				}
			}

			if (Pass == 0)
			{
				KeepRoot = BestRoot;
				continue;
			}

			// Consumed
			FanMin[BestRoot] = -1;
			const int32 NewVert = NumV + static_cast<int32>(DupOf.size());
			DupOf.push_back(Vert);

			for (int32 i = 0; i < Deg; ++i)
			{
				if (Find(i) != BestRoot)
				{
					continue;
				}

				const int32 Tri = Tris[i];
				for (int32 k = 0; k < 3; ++k)
				{
					if (NewF[Tri][k] == Vert)
					{
						NewF[Tri][k] = NewVert;
					}
				}
			}
		}
	}

	if (DupOf.empty())
	{
		JOULE_LOG(Display, Stitch, "Make-manifold: no-op, already 2-manifold (%d verts, %d faces) (%.3fs)", NumV, NumF, NowSeconds() - T0);
		return 0;
	}

	// Grow the vertex arrays (duplicates inherit the source vertex's position / UV / provenance), rewrite F.
	const int32 Add = static_cast<int32>(DupOf.size());
	MatX NewRest(NumV + Add, 3);
	NewRest.topRows(NumV) = Mesh.VRest;

	const bool bHasUv = (Mesh.V.rows() == NumV && Mesh.V.cols() == 2);
	MatX NewUv;
	if (bHasUv)
	{
		NewUv.resize(NumV + Add, 2);
		NewUv.topRows(NumV) = Mesh.V;
	}

	const bool bHasOrigin = (Mesh.Origin.size() == NumV);
	VecXi NewOrigin;
	if (bHasOrigin)
	{
		NewOrigin.resize(NumV + Add);
		NewOrigin.head(NumV) = Mesh.Origin;
	}

	for (int32 i = 0; i < Add; ++i)
	{
		const int32 Src = DupOf[i];
		NewRest.row(NumV + i) = Mesh.VRest.row(Src);
		if (bHasUv)
		{
			NewUv.row(NumV + i) = Mesh.V.row(Src);
		}

		if (bHasOrigin)
		{
			NewOrigin(NumV + i) = Mesh.Origin(Src);
		}
	}

	Mesh.VRest = NewRest;
	if (bHasUv)
	{
		Mesh.V = NewUv;
	}

	if (bHasOrigin)
	{
		Mesh.Origin = NewOrigin;
	}

	// Duplicates inherit the side override of the vertex they were split from
	if (!Topology.VoxOverrides().empty())
	{
		std::vector<int32> NewToOld(NumV + Add);
		for (int32 Vert = 0; Vert < NumV; ++Vert)
		{
			NewToOld[Vert] = Vert;
		}

		for (int32 i = 0; i < Add; ++i)
		{
			NewToOld[NumV + i] = DupOf[i];
		}

		Topology.Remap(NewToOld);
	}

	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		Mesh.F.row(Tri) << NewF[Tri][0], NewF[Tri][1], NewF[Tri][2];
	}

	Mesh.ComputeFeatures();

	JOULE_LOG(Display, Stitch, "Make-manifold: split %d over-merged vert(s) -> 2-manifold (nV %d->%d) (%.3fs)",
	         Add, NumV, NumV + Add, NowSeconds() - T0);

	return Add;
}

int32 JOULE::ValidatePinches(const FMesh& Mesh, const char* Stage)
{
	const double T0 = NowSeconds();
	const int32 NumF = Mesh.NumFaces();

	if (NumF == 0)
	{
		return 0;
	}

	FBoundaryReport Report = BuildBoundaryReport(UndirectedEdgeCounts(Mesh));
	std::vector<int32>& Pinches = Report.PinchVerts;
	std::vector<FNonManifoldEdge>& NmEdges = Report.NonManifoldEdges;

	std::vector<double> Stiffs(NumF);
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		const Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0));
		const Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1));
		const Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2));
		const double Area = 0.5 * (B - A).cross(C - A).norm();
		const double MaxEdge2 = std::max((B - A).squaredNorm(), std::max((C - B).squaredNorm(), (A - C).squaredNorm()));
		Stiffs[Tri] = (Area > 0.0) ? MaxEdge2 / (Area * Area) : GDegenerateStiffness;
	}

	std::vector<double> SortedStiff = Stiffs;
	std::nth_element(SortedStiff.begin(), SortedStiff.begin() + NumF / 2, SortedStiff.end());
	const double StiffCap = SortedStiff[NumF / 2] * GStiffnessCapRatio;

	std::vector<int32> IllTris;
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		if (Stiffs[Tri] > StiffCap)
		{
			IllTris.push_back(Tri);
		}
	}

	std::sort(IllTris.begin(), IllTris.end(), [&](int32 A, int32 B) { return Stiffs[A] > Stiffs[B]; });

	if (Pinches.empty() && NmEdges.empty() && IllTris.empty())
	{
		JOULE_LOG(Display, MeshCheck, "%hs: clean (%d verts, %d faces) (%.3fs)", Stage, Mesh.NumVerts(), NumF, NowSeconds() - T0);
		return 0;
	}

	const double WorstStiff = IllTris.empty() ? 0.0 : Stiffs[IllTris[0]];
	JOULE_LOG(Display, MeshCheck, "%hs: %d boundary PINCH vert(s), %d non-manifold edge(s), %d ill-conditioned tri(s) (worst stiffness %.2e, cap %.2e) (%.3fs)",
	         Stage, static_cast<int32>(Pinches.size()), static_cast<int32>(NmEdges.size()),
	         static_cast<int32>(IllTris.size()), WorstStiff, StiffCap, NowSeconds() - T0);

	LogPinchVerts(Mesh, Pinches, Report.BoundaryDegree);
	LogNonManifoldEdges(Mesh, NmEdges);
	LogIllConditionedTris(Mesh, IllTris, Stiffs);

	return static_cast<int32>(Pinches.size());
}
