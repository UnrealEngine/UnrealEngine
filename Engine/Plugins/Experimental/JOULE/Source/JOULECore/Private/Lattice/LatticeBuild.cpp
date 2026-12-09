// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Lattice/LatticeBuild.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Lattice/CutCollar.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldSamples.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeCarry.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeCore.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeDiag.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeFrame.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULE/Core/JouleConfig.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

static bool ConeTooWide(const JOULE::FRefineContext& Ctx, const std::vector<JOULE::FFrag>& Frags)
{
	if (Ctx.ConeCos < -1.0 || Frags.empty())
	{
		return false;
	}

	JOULE::Vec3 MeanNormal = JOULE::Vec3::Zero();
	int32 LastTri = -1;

	for (const JOULE::FFrag& Frag : Frags)
	{
		if (Frag.Tri == LastTri)
		{
			continue;
		}

		LastTri = Frag.Tri;
		MeanNormal += Ctx.TriAreas[Frag.Tri] * Ctx.TriNormals[Frag.Tri];
	}

	const double MeanLen = MeanNormal.norm();
	if (MeanLen <= 1e-30)
	{
		return true;
	}

	MeanNormal /= MeanLen;

	LastTri = -1;

	for (const JOULE::FFrag& Frag : Frags)
	{
		if (Frag.Tri == LastTri)
		{
			continue;
		}

		LastTri = Frag.Tri;

		if (Ctx.TriNormals[Frag.Tri].dot(MeanNormal) < Ctx.ConeCos)
		{
			return true;
		}
	}

	return false;
}

static bool FragmentInBox(const JOULE::FRefineContext& Ctx, JOULE::FRefineTask& Task, int32 Tri, const JOULE::Vec3& Lo, const JOULE::Vec3& Hi, JOULE::FFrag& OutFrag)
{
	const JOULE::FTriGeo& Geo = Ctx.TriGeo[Tri];
	const JOULE::Vec3& A = Geo.A;
	const JOULE::Vec3& B = Geo.B;
	const JOULE::Vec3& C = Geo.C;
	const JOULE::Vec3& TriLo = Geo.Lo;
	const JOULE::Vec3& TriHi = Geo.Hi;

	for (int32 k = 0; k < 3; ++k)
	{
		if (TriHi(k) < Lo(k) || TriLo(k) > Hi(k))
		{
			return false;
		}
	}

	const double FullArea = Ctx.TriAreas[Tri];
	if (FullArea <= 0.0)
	{
		return false;
	}

	bool bInside = true;
	for (int32 k = 0; k < 3; ++k)
	{
		if (TriLo(k) < Lo(k) || TriHi(k) > Hi(k))
		{
			bInside = false;
			break;
		}
	}

	if (bInside)
	{
		OutFrag = {Tri, FullArea, JOULE::Vec3((A + B + C) / 3.0)};
		return true;
	}

	Task.ClipScratch.clear();
	JOULE::Geometry::ClipTriangleToVoxel(A, B, C, Lo, Hi, Task.ClipScratch);

	const int32 PointCount = static_cast<int32>(Task.ClipScratch.size());
	if (PointCount < 3)
	{
		return false;
	}

	double Area = 0.0;
	JOULE::Vec3 CentroidAcc = JOULE::Vec3::Zero();

	for (int32 i = 1; i + 1 < PointCount; ++i)
	{
		const double FanArea = 0.5 * ((Task.ClipScratch[i] - Task.ClipScratch[0]).cross(Task.ClipScratch[i + 1] - Task.ClipScratch[0])).norm();
		Area += FanArea;
		CentroidAcc += FanArea * (Task.ClipScratch[0] + Task.ClipScratch[i] + Task.ClipScratch[i + 1]) / 3.0;
	}

	if (Area <= 1e-30)
	{
		return false;
	}

	OutFrag = {Tri, Area, JOULE::Vec3(CentroidAcc / Area)};
	return true;
}

static void SplitFrags(const JOULE::FRefineContext& Ctx, int32 Depth, const int32 I[3],
                       const std::vector<JOULE::FFrag>& Frags, std::array<std::vector<JOULE::FFrag>, 8>& Out)
{
	JOULE::Vec3 Lo;
	JOULE::Vec3 Hi;
	JOULE::CellBox(Ctx.PMin, Ctx.RootWidth, Depth, I, Lo, Hi);
	const JOULE::Vec3 Mid = 0.5 * (Lo + Hi);

	for (const JOULE::FFrag& Frag : Frags)
	{
		int32 Octant = 0;
		for (int32 k = 0; k < 3; ++k)
		{
			if (Frag.Centroid(k) >= Mid(k))
			{
				Octant |= 1 << (2 - k);
			}
		}

		JOULE_CHECK(Octant >= 0 && Octant < 8);
		Out[Octant].push_back(Frag);
	}
}

static void ChildCell(const int32 I[3], int32 Octant, int32 OutChild[3])
{
	for (int32 k = 0; k < 3; ++k)
	{
		OutChild[k] = 2 * I[k] + JOULE::GCornerOffsets[Octant][k];
	}
}

static void SplitGeo(const JOULE::FRefineContext& Ctx, JOULE::FRefineTask& Task, int32 Depth, const int32 I[3],
                     const std::vector<int32>& Geo, std::array<std::vector<int32>, 8>& Out)
{
	JOULE::FFrag Frag;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		Out[Octant].clear();
	}

	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		int32 Child[3];
		ChildCell(I, Octant, Child);
		JOULE::Vec3 Lo;
		JOULE::Vec3 Hi;
		JOULE::CellBox(Ctx.PMin, Ctx.RootWidth, Depth + 1, Child, Lo, Hi);

		for (int32 Tri : Geo)
		{
			if (FragmentInBox(Ctx, Task, Tri, Lo, Hi, Frag))
			{
				Out[Octant].push_back(Tri);
			}
		}
	}
}

static void AppendLeaf(std::vector<JOULE::FLeaf>& Leaves, int32 Depth, const int32 I[3], const std::vector<JOULE::FFrag>& Frags)
{
	JOULE::FLeaf Leaf;
	Leaf.Depth = Depth;
	for (int32 k = 0; k < 3; ++k)
	{
		Leaf.I[k] = I[k];
	}

	Leaf.Tris.reserve(Frags.size());
	for (const JOULE::FFrag& Frag : Frags)
	{
		Leaf.Tris.push_back(Frag.Tri);
	}

	Leaves.push_back(std::move(Leaf));
}

static int32 CarriedAtOrBelow(const JOULE::FRefineContext& Ctx, int32 Depth, const int32 I[3])
{
	const uint64 Key = JOULE::CellKey(Depth, I[0], I[1], I[2]);
	int32 Floor = -1;

	const auto Carried = Ctx.CarriedDepth.find(Key);
	if (Carried != Ctx.CarriedDepth.end())
	{
		Floor = Carried->second;
	}

	const auto Balance = Ctx.BalanceFloor.find(Key);
	if (Balance != Ctx.BalanceFloor.end() && Balance->second > Floor)
	{
		Floor = Balance->second;
	}

	return Floor;
}

static double RefineCell(const JOULE::FRefineContext& Ctx, JOULE::FRefineTask& Task, int32 Depth, const int32 I[3],
                         const std::vector<JOULE::FFrag>& Frags, const std::vector<int32>& Geo, int32 PatienceLeft, bool bEmit);

static double RefineChildren(const JOULE::FRefineContext& Ctx, JOULE::FRefineTask& Task, int32 Depth, const int32 I[3],
                             const std::array<std::vector<JOULE::FFrag>, 8>& ChildFrags,
                             const std::array<std::vector<int32>, 8>& ChildGeo,
                             const bool bDescend[8], int32 ChildPatience, bool bEmit)
{
	size_t ChildWork = 0;
	int32 DescendCount = 0;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (bDescend[Octant])
		{
			++DescendCount;
			ChildWork += ChildFrags[Octant].size() + ChildGeo[Octant].size();
		}
	}

	if (DescendCount < 2 || ChildWork < JOULE::GAdaptParallelMinWork)
	{
		double Total = 0.0;
		for (int32 Octant = 0; Octant < 8; ++Octant)
		{
			if (!bDescend[Octant])
			{
				continue;
			}

			int32 Child[3];
			ChildCell(I, Octant, Child);
			Total += RefineCell(Ctx, Task, Depth + 1, Child, ChildFrags[Octant], ChildGeo[Octant], ChildPatience, bEmit);
		}

		return Total;
	}

	std::array<JOULE::FRefineTask, 8> Forks;
	std::array<double, 8> ForkResiduals{};

	ParallelFor(8, [&Ctx, &Forks, &ForkResiduals, &ChildFrags, &ChildGeo, bDescend, I, Depth, ChildPatience, bEmit](int32 Octant)
	{
		if (!bDescend[Octant])
		{
			return;
		}

		int32 Child[3];
		ChildCell(I, Octant, Child);
		ForkResiduals[Octant] = RefineCell(Ctx, Forks[Octant], Depth + 1, Child, ChildFrags[Octant], ChildGeo[Octant], ChildPatience, bEmit);
	});

	double Total = 0.0;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (!bDescend[Octant])
		{
			continue;
		}

		Total += ForkResiduals[Octant];
		Task.Leaves.insert(Task.Leaves.end(),
			std::make_move_iterator(Forks[Octant].Leaves.begin()), std::make_move_iterator(Forks[Octant].Leaves.end()));
		Task.NonMonotoneCount += Forks[Octant].NonMonotoneCount;
		Task.WorstNonMonotoneExcess = std::max(Task.WorstNonMonotoneExcess, Forks[Octant].WorstNonMonotoneExcess);
	}

	return Total;
}

static double RefineCell(const JOULE::FRefineContext& Ctx, JOULE::FRefineTask& Task, int32 Depth, const int32 I[3],
                         const std::vector<JOULE::FFrag>& Frags, const std::vector<int32>& Geo, int32 PatienceLeft, bool bEmit)
{
	int32 Cell[3] = {I[0], I[1], I[2]};
	JOULE::Vec3 Lo;
	JOULE::Vec3 Hi;
	JOULE::CellBox(Ctx.PMin, Ctx.RootWidth, Depth, Cell, Lo, Hi);

	const double CellResidual = JOULE::LeafFitResidual(Ctx.TriNormals, Frags, Lo, Hi, Ctx.InvNorm);

	const bool bCone = (Depth < Ctx.MaxDepth) && ConeTooWide(Ctx, Frags);
	const bool bForced = (Depth < Ctx.MaxDepth) && (bCone || CarriedAtOrBelow(Ctx, Depth, Cell) > Depth);
	const bool bLeafStop = !bForced && (Depth >= Ctx.MaxDepth
	                    || (CellResidual / std::max<size_t>(1, Frags.size())) <= Ctx.ErrFloor);

	if (bLeafStop)
	{
		if (bEmit)
		{
			AppendLeaf(Task.Leaves, Depth, Cell, Frags);
		}
		return CellResidual;
	}

	std::array<std::vector<JOULE::FFrag>, 8> ChildFrags;
	SplitFrags(Ctx, Depth, Cell, Frags, ChildFrags);
	std::array<std::vector<int32>, 8> ChildGeo;
	SplitGeo(Ctx, Task, Depth, Cell, Geo, ChildGeo);

	double ChildResidualSum = 0.0;
	int32 NonEmptyCount = 0;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (ChildFrags[Octant].empty())
		{
			continue;
		}

		++NonEmptyCount;

		int32 Child[3];
		ChildCell(Cell, Octant, Child);
		JOULE::Vec3 ChildLo;
		JOULE::Vec3 ChildHi;
		JOULE::CellBox(Ctx.PMin, Ctx.RootWidth, Depth + 1, Child, ChildLo, ChildHi);
		ChildResidualSum += JOULE::LeafFitResidual(Ctx.TriNormals, ChildFrags[Octant], ChildLo, ChildHi, Ctx.InvNorm);
	}

	double Drop = CellResidual - ChildResidualSum;
	if (Drop < -1e-12 * std::max(CellResidual, 1e-300))
	{
		++Task.NonMonotoneCount;
		const double Excess = (CellResidual > 0.0) ? (ChildResidualSum - CellResidual) / CellResidual : 1.0;
		if (Excess > Task.WorstNonMonotoneExcess)
		{
			Task.WorstNonMonotoneExcess = Excess;
		}

		Drop = 0.0;
	}

	bool bCommit = bForced || ((CellResidual > Ctx.EpsAbs) && (Drop > Ctx.EpsAbs) && (Drop / CellResidual >= Ctx.Tau) && NonEmptyCount >= 2);

	if (!bCommit && PatienceLeft > 0 && Drop > Ctx.EpsAbs && NonEmptyCount >= 2)
	{
		bool bProbe[8];
		for (int32 Octant = 0; Octant < 8; ++Octant)
		{
			bProbe[Octant] = !ChildFrags[Octant].empty();
		}

		const double SubtreeResidual = RefineChildren(Ctx, Task, Depth, Cell, ChildFrags, ChildGeo, bProbe, PatienceLeft - 1, false);
		if ((CellResidual - SubtreeResidual) / CellResidual >= Ctx.Tau)
		{
			bCommit = true;
		}
	}

	if (!bCommit)
	{
		if (bEmit)
		{
			AppendLeaf(Task.Leaves, Depth, Cell, Frags);
		}
		return CellResidual;
	}

	bool bDescend[8];
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		int32 Child[3];
		ChildCell(Cell, Octant, Child);
		bDescend[Octant] = !ChildFrags[Octant].empty() || !ChildGeo[Octant].empty()
			|| CarriedAtOrBelow(Ctx, Depth + 1, Child) >= Depth + 1;
	}

	return RefineChildren(Ctx, Task, Depth, Cell, ChildFrags, ChildGeo, bDescend, Ctx.Patience, bEmit);
}



static void LogLatticeDiagnostics(const JOULE::FRefineContext& Ctx, const std::vector<JOULE::FFrag>& RootFrags,
                                  const std::vector<JOULE::FLeaf>& Leaves, double RootResidual, int32 DeepestLeaf,
                                  int32 NonMonotoneCount, double WorstNonMonotoneExcess,
                                  double NormDeg, bool bBalance21, int32 BalancePassCount, int32 BalanceForcedCount)
{
	const int32 LeafCount = static_cast<int32>(Leaves.size());
	const int32 FaceCount = static_cast<int32>(Ctx.F.rows());

	// WHY did/didn't the root subdivide? (Recompute the level-1 8-way split drop vs the gate.)
	const int32 Zero[3] = {0, 0, 0};
	std::array<std::vector<JOULE::FFrag>, 8> ChildFrags;
	SplitFrags(Ctx, 0, Zero, RootFrags, ChildFrags);

	double ChildResidualSum = 0.0;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (ChildFrags[Octant].empty())
		{
			continue;
		}

		int32 Child[3];
		ChildCell(Zero, Octant, Child);
		JOULE::Vec3 ChildLo;
		JOULE::Vec3 ChildHi;
		JOULE::CellBox(Ctx.PMin, Ctx.RootWidth, 1, Child, ChildLo, ChildHi);
		ChildResidualSum += LeafFitResidual(Ctx.TriNormals, ChildFrags[Octant], ChildLo, ChildHi, Ctx.InvNorm);
	}

	const double Drop = RootResidual > 0 ? (RootResidual - ChildResidualSum) / RootResidual : 0.0;
	const double PerTri = RootResidual / std::max(1, FaceCount);
	const char* Why = (LeafCount > 1) ? "subdivided"
		: (PerTri <= Ctx.ErrFloor) ? "root already <= err_floor (good enough)"
		: (Drop < Ctx.Tau) ? "root split < tau (no >=tau gain from splitting)" : "root not split";

	JOULE_LOG(Display, Adaptive, "Lattice: leaves=%d maxdepth=%d | E_root=%.4g per-tri=%.3g root-split drop=%.1f%% (tau=%.0f%% floor=%.2g patience=%d) -> %hs",
		LeafCount, DeepestLeaf, RootResidual, PerTri, 100.0 * Drop, 100.0 * Ctx.Tau, Ctx.ErrFloor, Ctx.Patience, Why);

	if (NonMonotoneCount > 0)
	{
		JOULE_LOG(Display, Adaptive, "Non-monotone splits: %d (worst children/parent excess %.3g%%) -- clamped, so they can only stall a split, never corrupt one", NonMonotoneCount, 100.0 * WorstNonMonotoneExcess);
	}

	std::map<int32, int32> DepthHist;
	std::map<int32, int32> EmptyAtDepth;
	int32 WorstTriCount = 0;
	int32 WorstDepth    = -1;
	double WorstArea    = 0.0;
	double TotalArea    = 0.0;

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		TotalArea += JOULE::TriRestArea(Ctx.VRest, Ctx.F, Tri);
	}

	for (const JOULE::FLeaf& Leaf : Leaves)
	{
		++DepthHist[Leaf.Depth];
		if (Leaf.Tris.empty())
		{
			++EmptyAtDepth[Leaf.Depth];
			continue;
		}

		double LeafArea = 0.0;
		for (int32 Tri : Leaf.Tris)
		{
			LeafArea += JOULE::TriRestArea(Ctx.VRest, Ctx.F, Tri);
		}

		if (LeafArea > WorstArea)
		{
			WorstArea = LeafArea;
			WorstTriCount = static_cast<int32>(Leaf.Tris.size());
			WorstDepth = Leaf.Depth;
		}
	}

	const std::string Hist = JOULE::FormatDepthHistogram(DepthHist, EmptyAtDepth);
	JOULE_LOG(Display, Adaptive, "Leaf depths:%hs | biggest-content leaf: depth %d holds %d tris = %.1f%% of the surface area | cone gate %.0fdeg, 2:1 balance %hs (%d passes, %d forcings)",
		Hist.c_str(), WorstDepth, WorstTriCount,
		TotalArea > 0.0 ? 100.0 * WorstArea / TotalArea : 0.0,
		NormDeg, bBalance21 ? "on" : "off", BalancePassCount, BalanceForcedCount);
}

JOULE::FLatticeKey JOULE::LatticeKeyOf(const FBuildContext& Ctx, int32 Res, const FFieldTopology& Topology)
{
	const FJOULEConfig& Settings = Ctx.Config;

	FLatticeKey Key;
	Key.Res = Res;
	Key.Tau = Settings.Lattice.Tau;
	Key.ErrFloor = Settings.Lattice.ErrFloor;
	Key.NormDeg = Settings.Lattice.MaxNormalDeg;
	Key.Patience = Settings.Lattice.Patience;
	Key.MaxDepth = Settings.Lattice.MaxDepth;
	Key.bBalanced = Settings.Lattice.bBalance21;
	Key.RefineCount = static_cast<int32>(Topology.RefineCells().size());

	return Key;
}

std::shared_ptr<const JOULE::FFieldLattice> JOULE::BuildFieldLattice(const FBuildContext& Build, const FMesh& Mesh, const FFieldTopology& Topology,
                                                                     const FLatticeFrame& Frame, FLatticeCarry& InOutCarry)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BuildFieldLattice);

	const FClock::time_point TimeStart = FClock::now();

	const FJOULEConfig& Settings = Build.Config;

	const MatX& VRest     = Mesh.VRest;
	const MatXi& F        = Mesh.F;
	const int32 FaceCount = Mesh.NumFaces();
	const int32 Res       = Frame.Res;

	const Vec3 PMin        = Frame.PMin;
	const double Scale     = Frame.Scale;
	const double RootWidth = Res / Scale;

	const std::vector<std::array<int32, 4>>& RefineCells = Topology.RefineCells();
	std::vector<std::array<int32, 4>>& Leaves = InOutCarry.Leaves;
	FLatticeStamp& Stamp = InOutCarry.Stamp;

	// Global scale so the fit residual is a relative, comparable measure.
	const double InvNorm = 1.0 / (RootWidth * RootWidth);

	std::vector<Vec3> TriNormals(FaceCount);
	std::vector<double> TriAreas(FaceCount);
	std::vector<FTriGeo> TriGeo(FaceCount);
	double SurfaceArea = 0.0;

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const Vec3 Edge0 = (VRest.row(F(Tri, 1)) - VRest.row(F(Tri, 0))).transpose();
		const Vec3 Edge1 = (VRest.row(F(Tri, 2)) - VRest.row(F(Tri, 0))).transpose();
		const Vec3 Normal = Edge0.cross(Edge1);
		const double NormalLen = Normal.norm();
		TriAreas[Tri] = 0.5 * NormalLen;
		SurfaceArea += TriAreas[Tri];
		TriNormals[Tri] = NormalLen > 1e-30 ? Vec3(Normal / NormalLen) : Vec3(0, 0, 1);

		FTriGeo& Geo = TriGeo[Tri];
		Geo.A = VRest.row(F(Tri, 0)).transpose();
		Geo.B = VRest.row(F(Tri, 1)).transpose();
		Geo.C = VRest.row(F(Tri, 2)).transpose();
		Geo.Lo = Geo.A.cwiseMin(Geo.B).cwiseMin(Geo.C);
		Geo.Hi = Geo.A.cwiseMax(Geo.B).cwiseMax(Geo.C);
	}

	const double Tau      = Settings.Lattice.Tau;
	const double ErrFloor = Settings.Lattice.ErrFloor;
	const double EpsRel   = 1e-9;
	const double ConeCos  = (Settings.Lattice.MaxNormalDeg > 0.0)
		? std::cos(Settings.Lattice.MaxNormalDeg * GPi / 180.0) : -2.0;

	int32 MaxDepth = std::max(0, Settings.Lattice.MaxDepth);

	for (const std::array<int32, 4>& Refine : RefineCells)
	{
		MaxDepth = std::max(MaxDepth, Refine[0] + 1);
	}

	const int32 Patience = std::max(0, Settings.Lattice.Patience);

	FCutSet CollarCuts = Topology.Cuts();
	std::vector<std::array<int32, 4>> TurnCells;
	GrowCutCollar(Mesh, PMin, RootWidth, CollarCuts, &TurnCells);

	bool bCutsHosted = true;
	if (!Leaves.empty())
	{
		for (const FCutFace& Cut : CollarCuts.All())
		{
			int32 Cells[2][3] = {{Cut.I[0], Cut.I[1], Cut.I[2]}, {Cut.I[0], Cut.I[1], Cut.I[2]}};
			Cells[1][Cut.Axis] -= 1;
			const int32 NumCells = Cells[1][Cut.Axis] >= 0 ? 2 : 1;

			for (int32 Side = 0; Side < NumCells && bCutsHosted; ++Side)
			{
				bool bHit = false;

				for (const std::array<int32, 4>& Leaf : Leaves)
				{
					if (Leaf[0] < Cut.Depth)
					{
						continue;
					}

					const int32 Shift = Leaf[0] - Cut.Depth;
					if ((Leaf[1] >> Shift) == Cells[Side][0] && (Leaf[2] >> Shift) == Cells[Side][1]
					    && (Leaf[3] >> Shift) == Cells[Side][2])
					{
						bHit = true;
						break;
					}
				}

				if (!bHit)
				{
					bCutsHosted = false;
				}
			}
		}

		for (const std::array<int32, 4>& Turn : TurnCells)
		{
			if (!bCutsHosted)
			{
				break;
			}

			if (Turn[0] + 1 > MaxDepth)
			{
				continue;
			}

			for (const std::array<int32, 4>& Leaf : Leaves)
			{
				if (Leaf[0] > Turn[0])
				{
					continue;
				}

				const int32 Shift = Turn[0] - Leaf[0];
				if ((Turn[1] >> Shift) == Leaf[1] && (Turn[2] >> Shift) == Leaf[2] && (Turn[3] >> Shift) == Leaf[3])
				{
					bCutsHosted = false;
					break;
				}
			}
		}
	}

	const bool bTreeExact = bCutsHosted && !Leaves.empty()
		&& Stamp.Res == Res && Stamp.Scale == Scale && Stamp.PMin == PMin
		&& Stamp.Area >= 0.0
		&& std::abs(Stamp.Area - SurfaceArea) <= 1e-12 * std::max(1.0, SurfaceArea)
		&& Stamp.Tau == Tau && Stamp.ErrFloor == ErrFloor
		&& Stamp.NormDeg == Settings.Lattice.MaxNormalDeg
		&& Stamp.Patience == Patience && Stamp.MaxDepth == MaxDepth
		&& Stamp.bBalanced == Settings.Lattice.bBalance21
		&& Stamp.RefineCount == static_cast<int32>(RefineCells.size());

	// One centroid per triangle feeds the tree
	const FFieldSampleConfig TreeSampleConfig;

	std::vector<FFrag> RootFrags;

	std::vector<int32> RootGeo;

	double RootResidual = 0.0;
	double EpsAbs = 0.0;

	if (!bTreeExact)
	{
		const std::vector<FFieldSample> TreeSamples = BuildFieldSamples(VRest, F, TreeSampleConfig);
		RootFrags.reserve(TreeSamples.size());
		for (const FFieldSample& Sample : TreeSamples)
		{
			if (Sample.Area > 0.0)
			{
				RootFrags.push_back({Sample.Tri, Sample.Area, Sample.Pos});
			}
		}

		Vec3 RootLo;
		Vec3 RootHi;
		{
			const int32 Zero[3] = {0, 0, 0};
			CellBox(PMin, RootWidth, 0, Zero, RootLo, RootHi);
		}

		RootGeo.reserve(static_cast<size_t>(F.rows()));
		for (int32 Tri = 0; Tri < static_cast<int32>(F.rows()); ++Tri)
		{
			RootGeo.push_back(Tri);
		}

		RootResidual = LeafFitResidual(TriNormals, RootFrags, RootLo, RootHi, InvNorm);
		EpsAbs = EpsRel * std::max(RootResidual, 1e-300);
	}

	std::vector<FLeaf> Built;

	const bool bCarryValid = !Leaves.empty()
		&& Stamp.Res == Res
		&& Stamp.Scale == Scale
		&& Stamp.PMin == PMin;

	if (!Leaves.empty() && !bCarryValid)
	{
		JOULE_LOG(Display, Adaptive, "Grid frame moved -> discarding %d carried leaves (tree may coarsen once)",
			static_cast<int32>(Leaves.size()));
	}

	std::unordered_map<uint64, int32> CarriedDepth;
	if (bCarryValid)
	{
		CarriedDepth.reserve(Leaves.size() * 8);

		for (const std::array<int32, 4>& Carried : Leaves)
		{
			const int32 CarriedLeafDepth = Carried[0];
			for (int32 Depth = 0; Depth <= CarriedLeafDepth; ++Depth)
			{
				const int32 Shift = CarriedLeafDepth - Depth;
				const uint64 Key = CellKey(Depth, Carried[1] >> Shift, Carried[2] >> Shift, Carried[3] >> Shift);
				const auto Found = CarriedDepth.find(Key);
				if (Found == CarriedDepth.end() || Found->second < CarriedLeafDepth)
				{
					CarriedDepth[Key] = CarriedLeafDepth;
				}
			}
		}
	}

	for (const FCutFace& Cut : CollarCuts.All())
	{
		int32 Cells[2][3] = {{Cut.I[0], Cut.I[1], Cut.I[2]}, {Cut.I[0], Cut.I[1], Cut.I[2]}};
		Cells[1][Cut.Axis] -= 1;
		const int32 NumCells = Cells[1][Cut.Axis] >= 0 ? 2 : 1;

		for (int32 Side = 0; Side < NumCells; ++Side)
		{
			for (int32 Depth = 0; Depth <= Cut.Depth; ++Depth)
			{
				const int32 Shift = Cut.Depth - Depth;
				const uint64 Key = CellKey(Depth, Cells[Side][0] >> Shift, Cells[Side][1] >> Shift, Cells[Side][2] >> Shift);
				const auto Found = CarriedDepth.find(Key);
				if (Found == CarriedDepth.end() || Found->second < Cut.Depth)
				{
					CarriedDepth[Key] = Cut.Depth;
				}
			}
		}
	}

	for (const std::array<int32, 4>& Turn : TurnCells)
	{
		const int32 NeedDepth = Turn[0] + 1;
		if (NeedDepth > MaxDepth)
		{
			continue;
		}

		for (int32 Octant = 0; Octant < 8; ++Octant)
		{
			const int32 Child[3] = {(Turn[1] << 1) | ((Octant >> 2) & 1),
			                        (Turn[2] << 1) | ((Octant >> 1) & 1),
			                        (Turn[3] << 1) | (Octant & 1)};

			for (int32 Depth = 0; Depth <= NeedDepth; ++Depth)
			{
				const int32 Shift = NeedDepth - Depth;
				const uint64 Key = CellKey(Depth, Child[0] >> Shift, Child[1] >> Shift, Child[2] >> Shift);
				const auto Found = CarriedDepth.find(Key);
				if (Found == CarriedDepth.end() || Found->second < NeedDepth)
				{
					CarriedDepth[Key] = NeedDepth;
				}
			}
		}
	}

	for (const std::array<int32, 4>& Refine : RefineCells)
	{
		const int32 NeedDepth = Refine[0] + 1;
		if (NeedDepth > MaxDepth)
		{
			continue;
		}

		for (int32 Octant = 0; Octant < 8; ++Octant)
		{
			const int32 Child[3] = {(Refine[1] << 1) | ((Octant >> 2) & 1),
			                        (Refine[2] << 1) | ((Octant >> 1) & 1),
			                        (Refine[3] << 1) | (Octant & 1)};

			for (int32 Depth = 0; Depth <= NeedDepth; ++Depth)
			{
				const int32 Shift = NeedDepth - Depth;
				const uint64 Key = CellKey(Depth, Child[0] >> Shift, Child[1] >> Shift, Child[2] >> Shift);
				const auto Found = CarriedDepth.find(Key);
				if (Found == CarriedDepth.end() || Found->second < NeedDepth)
				{
					CarriedDepth[Key] = NeedDepth;
				}
			}
		}
	}

	std::unordered_map<uint64, int32> BalanceFloor;

	FRefineContext Ctx{VRest, F, TriAreas, TriNormals, TriGeo, PMin, RootWidth, InvNorm, Tau, ErrFloor, EpsAbs,
	                   ConeCos, MaxDepth, Patience, CarriedDepth, BalanceFloor};

	int32 BalancePassCount        = 0;
	int32 BalanceForcedCount      = 0;
	int32 NonMonotoneCount        = 0;
	double WorstNonMonotoneExcess = 0.0;
	if (bTreeExact)
	{
		Built.reserve(Leaves.size());
		for (const std::array<int32, 4>& Carried : Leaves)
		{
			FLeaf Leaf;
			Leaf.Depth = Carried[0];
			for (int32 k = 0; k < 3; ++k)
			{
				Leaf.I[k] = Carried[k + 1];
			}

			Built.push_back(std::move(Leaf));
		}
	}
	else
	{
		for (int32 Pass = 0; Pass <= MaxDepth + 1; ++Pass)
		{
			FRefineTask RootTask;
			{
				const int32 Zero[3] = {0, 0, 0};
				RefineCell(Ctx, RootTask, 0, Zero, RootFrags, RootGeo, Patience, true);
			}

			Built = std::move(RootTask.Leaves);
			NonMonotoneCount += RootTask.NonMonotoneCount;
			WorstNonMonotoneExcess = std::max(WorstNonMonotoneExcess, RootTask.WorstNonMonotoneExcess);
			++BalancePassCount;

			if (!Settings.Lattice.bBalance21)
			{
				break;
			}

			// Deepest leaf at or below every (depth, cell) of the tree just built.
			std::unordered_map<uint64, int32> Deepest;
			Deepest.reserve(Built.size() * 4);

			for (const FLeaf& Leaf : Built)
			{
				for (int32 Depth = 0; Depth <= Leaf.Depth; ++Depth)
				{
					const int32 Shift = Leaf.Depth - Depth;
					const uint64 Key = CellKey(Depth, Leaf.I[0] >> Shift, Leaf.I[1] >> Shift, Leaf.I[2] >> Shift);
					const auto Found = Deepest.find(Key);
					if (Found == Deepest.end() || Found->second < Leaf.Depth)
					{
						Deepest[Key] = Leaf.Depth;
					}
				}
			}

			int32 AddedCount = 0;
			for (const FLeaf& Leaf : Built)
			{
				if (Leaf.Depth >= MaxDepth)
				{
					continue;
				}

				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					for (int32 Sign = -1; Sign <= 1; Sign += 2)
					{
						int32 Neighbor[3] = {Leaf.I[0], Leaf.I[1], Leaf.I[2]};
						Neighbor[Axis] += Sign;

						if (Neighbor[Axis] < 0 || Neighbor[Axis] >= (1 << Leaf.Depth))
						{
							continue;
						}

						const auto Found = Deepest.find(CellKey(Leaf.Depth, Neighbor[0], Neighbor[1], Neighbor[2]));
						if (Found == Deepest.end())
						{
							continue;
						}

						const int32 Need = std::min(Found->second - 1, MaxDepth);
						if (Need > Leaf.Depth)
						{
							RequireDepthFloor(BalanceFloor, Leaf.I, Leaf.Depth, Need);
							++AddedCount;
						}
					}
				}
			}

			BalanceForcedCount += AddedCount;

			if (AddedCount == 0)
			{
				break;
			}
		}
	}

	const int32 LeafCount = static_cast<int32>(Built.size());

	// Carry the subdivision forward, stamped with the frame it is expressed in.
	if (!bTreeExact)
	{
		const int32 CarriedCount = bCarryValid ? static_cast<int32>(Leaves.size()) : 0;
		Leaves.clear();
		Leaves.reserve(LeafCount);
		for (const FLeaf& Leaf : Built)
		{
			Leaves.push_back({Leaf.Depth, Leaf.I[0], Leaf.I[1], Leaf.I[2]});
		}

		Stamp.PMin = PMin;
		Stamp.Scale = Scale;
		Stamp.Res = Res;
		Stamp.Area = SurfaceArea;
		Stamp.Tau = Tau;
		Stamp.ErrFloor = ErrFloor;
		Stamp.NormDeg = Settings.Lattice.MaxNormalDeg;
		Stamp.Patience = Patience;
		Stamp.MaxDepth = MaxDepth;
		Stamp.RefineCount = static_cast<int32>(RefineCells.size());
		Stamp.bBalanced = Settings.Lattice.bBalance21;

		if (CarriedCount > 0 && LeafCount < CarriedCount)
		{
			JOULE_LOG(Warning, Adaptive, "Leaf count DROPPED %d -> %d (monotone refinement violated)",
				CarriedCount, LeafCount);
		}
	}

	int32 DeepestLeaf = 0;
	for (const FLeaf& Leaf : Built)
	{
		DeepestLeaf = std::max(DeepestLeaf, Leaf.Depth);
	}

	std::unordered_map<uint64, int32> CellLeaf;
	CellLeaf.reserve(LeafCount);

	for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
	{
		CellLeaf[CellKey(Built[Leaf].Depth, Built[Leaf].I[0], Built[Leaf].I[1], Built[Leaf].I[2])] = Leaf;
	}

	if (!bTreeExact)
	{
		LogLatticeDiagnostics(Ctx, RootFrags, Built, RootResidual, DeepestLeaf, NonMonotoneCount,
		                      WorstNonMonotoneExcess, Settings.Lattice.MaxNormalDeg, Settings.Lattice.bBalance21,
		                      BalancePassCount, BalanceForcedCount);
	}

	std::shared_ptr<FFieldLattice> Lattice = std::make_shared<FFieldLattice>();
	Lattice->PMin = PMin;
	Lattice->Scale = Scale;
	Lattice->Res = Res;
	Lattice->RootWidth = RootWidth;
	Lattice->NumLeaves = LeafCount;
	Lattice->DeepestLeaf = DeepestLeaf;
	Lattice->Leaves.reserve(LeafCount);

	for (const FLeaf& Leaf : Built)
	{
		Lattice->Leaves.push_back({Leaf.Depth, Leaf.I[0], Leaf.I[1], Leaf.I[2]});
	}

	Lattice->CellLeaf = std::move(CellLeaf);
	Lattice->Key = LatticeKeyOf(Build, Res, Topology);

	JOULE_LOG(Display, Adaptive, "Lattice: tree %.1f ms (%hs)", JOULE::MsBetween(TimeStart, JOULE::FClock::now()), bTreeExact ? "REUSED" : "rebuilt");

	return Lattice;
}
