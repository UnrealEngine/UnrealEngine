// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULECore/Internal/JOULE/Voxel/LatticeCore.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "JOULECore/Internal/JOULE/Voxel/LatticeDiag.h"
#include "JOULECore/Internal/JOULE/Voxel/CutCollar.h"
#include "JOULECore/Internal/JOULE/Voxel/LeafQuadrature.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <chrono>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

static constexpr int32 GWeldPositionChunk = 256;
static constexpr int32 GLeafSurfaceTriChunk = 512;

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

	if (!Ctx.bParallelRefine || DescendCount < 2 || ChildWork < JOULE::GAdaptParallelMinWork)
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

	if (Ctx.ForceDepth >= 0)
	{
		if (Depth >= Ctx.ForceDepth)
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

		bool bDescend[8];
		for (int32 Octant = 0; Octant < 8; ++Octant)
		{
			bDescend[Octant] = !ChildFrags[Octant].empty() || !ChildGeo[Octant].empty();
		}

		return RefineChildren(Ctx, Task, Depth, Cell, ChildFrags, ChildGeo, bDescend, 0, bEmit);
	}

	const bool bCone = (Depth < Ctx.MaxDepth) && ConeTooWide(Ctx, Frags);
	const bool bForced = (Depth < Ctx.MaxDepth) && (bCone || CarriedAtOrBelow(Ctx, Depth, Cell) > Depth);
	const bool bLeafStop = !bForced && (Depth >= Ctx.MaxDepth || static_cast<int32>(Frags.size()) < Ctx.MinTri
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

std::shared_ptr<const JOULE::FFieldLattice> JOULE::BuildFieldLattice(FMesh& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BuildFieldLattice);

	const FClock::time_point TimeStart = FClock::now();

	const FJOULEConfig& Settings = BuildConfig(Mesh);

	const MatX& VRest     = Mesh.VRest;
	const MatXi& F        = Mesh.F;
	const int32 FaceCount = Mesh.NumFaces();
	const int32 Res       = Mesh.Field.Res;

	const FVoxelGrid Grid = Mesh.Field.bGridFrozen
		? FVoxelGrid{Mesh.Field.GridPMin, Mesh.Field.GridScale, Res}
		: FitVoxelGrid(VRest, Res);
	const Vec3 PMin        = Grid.PMin;
	const double Scale     = Grid.Scale;
	const double RootWidth = Res / Scale;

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

	for (const std::array<int32, 4>& Refine : Mesh.Field.RefineCells)
	{
		MaxDepth = std::max(MaxDepth, Refine[0] + 1);
	}

	const int32 MinTri     = Settings.Lattice.MinTri;
	const int32 Patience   = std::max(0, Settings.Lattice.Patience);
	const int32 ForceDepth = Settings.Lattice.ForceDepth >= 0 ? std::min(Settings.Lattice.ForceDepth, MaxDepth) : -1;

	FCutSet CollarCuts = Mesh.Field.Cuts;
	std::vector<std::array<int32, 4>> TurnCells;
	GrowCutCollar(Mesh, PMin, RootWidth, CollarCuts, &TurnCells);

	bool bCutsHosted = true;
	if (!Mesh.Field.Leaves.empty())
	{
		for (const FCutFace& Cut : CollarCuts.All())
		{
			int32 Cells[2][3] = {{Cut.I[0], Cut.I[1], Cut.I[2]}, {Cut.I[0], Cut.I[1], Cut.I[2]}};
			Cells[1][Cut.Axis] -= 1;
			const int32 NumCells = Cells[1][Cut.Axis] >= 0 ? 2 : 1;

			for (int32 Side = 0; Side < NumCells && bCutsHosted; ++Side)
			{
				bool bHit = false;

				for (const std::array<int32, 4>& Leaf : Mesh.Field.Leaves)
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

			for (const std::array<int32, 4>& Leaf : Mesh.Field.Leaves)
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

	const bool bTreeExact = bCutsHosted && !Mesh.Field.Leaves.empty()
		&& Mesh.Field.LeavesRes == Res && Mesh.Field.LeavesScale == Scale && Mesh.Field.LeavesPMin == PMin
		&& Mesh.Field.LeavesArea >= 0.0
		&& std::abs(Mesh.Field.LeavesArea - SurfaceArea) <= 1e-12 * std::max(1.0, SurfaceArea)
		&& Mesh.Field.LeavesTau == Tau && Mesh.Field.LeavesFloor == ErrFloor
		&& Mesh.Field.LeavesNormDeg == Settings.Lattice.MaxNormalDeg
		&& Mesh.Field.LeavesPatience == Patience && Mesh.Field.LeavesMaxDepth == MaxDepth
		&& Mesh.Field.LeavesMinTri == MinTri && Mesh.Field.LeavesForceDepth == Settings.Lattice.ForceDepth
		&& Mesh.Field.LeavesSampleTotal == Settings.Lattice.SampleTotal
		&& Mesh.Field.bLeavesBalanced == Settings.Lattice.bBalance21
		&& Mesh.Field.LeavesRefineCount == static_cast<int32>(Mesh.Field.RefineCells.size());

	FFieldSampleConfig TreeSampleConfig;
	TreeSampleConfig.TotalSamples = Settings.Lattice.SampleTotal;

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

	std::vector<FLeaf> Leaves;

	const bool bCarryValid = !Mesh.Field.Leaves.empty()
		&& Mesh.Field.LeavesRes == Res
		&& Mesh.Field.LeavesScale == Scale
		&& Mesh.Field.LeavesPMin == PMin;

	if (!Mesh.Field.Leaves.empty() && !bCarryValid)
	{
		JOULE_LOG(Display, Adaptive, "Grid frame moved -> discarding %d carried leaves (tree may coarsen once)",
			static_cast<int32>(Mesh.Field.Leaves.size()));
	}

	std::unordered_map<uint64, int32> CarriedDepth;
	if (bCarryValid)
	{
		CarriedDepth.reserve(Mesh.Field.Leaves.size() * 8);

		for (const std::array<int32, 4>& Carried : Mesh.Field.Leaves)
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

	for (const std::array<int32, 4>& Refine : Mesh.Field.RefineCells)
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
	                   ConeCos, MaxDepth, MinTri, Patience, ForceDepth, Settings.Lattice.bParallelRefine,
	                   CarriedDepth, BalanceFloor};

	int32 BalancePassCount        = 0;
	int32 BalanceForcedCount      = 0;
	int32 NonMonotoneCount        = 0;
	double WorstNonMonotoneExcess = 0.0;
	if (bTreeExact)
	{
		Leaves.reserve(Mesh.Field.Leaves.size());
		for (const std::array<int32, 4>& Carried : Mesh.Field.Leaves)
		{
			FLeaf Leaf;
			Leaf.Depth = Carried[0];
			for (int32 k = 0; k < 3; ++k)
			{
				Leaf.I[k] = Carried[k + 1];
			}

			Leaves.push_back(std::move(Leaf));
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

			Leaves = std::move(RootTask.Leaves);
			NonMonotoneCount += RootTask.NonMonotoneCount;
			WorstNonMonotoneExcess = std::max(WorstNonMonotoneExcess, RootTask.WorstNonMonotoneExcess);
			++BalancePassCount;

			if (!Settings.Lattice.bBalance21)
			{
				break;
			}

			// Deepest leaf at or below every (depth, cell) of the tree just built.
			std::unordered_map<uint64, int32> Deepest;
			Deepest.reserve(Leaves.size() * 4);

			for (const FLeaf& Leaf : Leaves)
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
			for (const FLeaf& Leaf : Leaves)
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

	const int32 LeafCount = static_cast<int32>(Leaves.size());

	// Carry the subdivision forward, stamped with the frame it is expressed in.
	if (!bTreeExact)
	{
		const int32 CarriedCount = bCarryValid ? static_cast<int32>(Mesh.Field.Leaves.size()) : 0;
		Mesh.Field.Leaves.clear();
		Mesh.Field.Leaves.reserve(LeafCount);
		for (const FLeaf& Leaf : Leaves)
		{
			Mesh.Field.Leaves.push_back({Leaf.Depth, Leaf.I[0], Leaf.I[1], Leaf.I[2]});
		}

		Mesh.Field.LeavesPMin = PMin;
		Mesh.Field.LeavesScale = Scale;
		Mesh.Field.LeavesRes = Res;
		Mesh.Field.LeavesArea = SurfaceArea;
		Mesh.Field.LeavesTau = Tau;
		Mesh.Field.LeavesFloor = ErrFloor;
		Mesh.Field.LeavesNormDeg = Settings.Lattice.MaxNormalDeg;
		Mesh.Field.LeavesPatience = Patience;
		Mesh.Field.LeavesMaxDepth = MaxDepth;
		Mesh.Field.LeavesMinTri = MinTri;
		Mesh.Field.LeavesForceDepth = Settings.Lattice.ForceDepth;
		Mesh.Field.LeavesSampleTotal = Settings.Lattice.SampleTotal;
		Mesh.Field.LeavesRefineCount = static_cast<int32>(Mesh.Field.RefineCells.size());
		Mesh.Field.bLeavesBalanced = Settings.Lattice.bBalance21;

		if (CarriedCount > 0 && LeafCount < CarriedCount)
		{
			JOULE_LOG(Warning, Adaptive, "Leaf count DROPPED %d -> %d (monotone refinement violated)",
				CarriedCount, LeafCount);
		}
	}

	int32 DeepestLeaf = 0;
	for (const FLeaf& Leaf : Leaves)
	{
		DeepestLeaf = std::max(DeepestLeaf, Leaf.Depth);
	}

	std::unordered_map<uint64, int32> CellLeaf;
	CellLeaf.reserve(LeafCount);

	for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
	{
		CellLeaf[CellKey(Leaves[Leaf].Depth, Leaves[Leaf].I[0], Leaves[Leaf].I[1], Leaves[Leaf].I[2])] = Leaf;
	}

	if (!bTreeExact)
	{
		LogLatticeDiagnostics(Ctx, RootFrags, Leaves, RootResidual, DeepestLeaf, NonMonotoneCount,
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

	for (const FLeaf& Leaf : Leaves)
	{
		Lattice->Leaves.push_back({Leaf.Depth, Leaf.I[0], Leaf.I[1], Leaf.I[2]});
	}

	Lattice->CellLeaf = std::move(CellLeaf);

	Lattice->Tau = Settings.Lattice.Tau;
	Lattice->ErrFloor = Settings.Lattice.ErrFloor;
	Lattice->NormDeg = Settings.Lattice.MaxNormalDeg;
	Lattice->Patience = Settings.Lattice.Patience;
	Lattice->MaxDepthKnob = Settings.Lattice.MaxDepth;
	Lattice->MinTri = Settings.Lattice.MinTri;
	Lattice->ForceDepth = Settings.Lattice.ForceDepth;
	Lattice->SampleTotal = Settings.Lattice.SampleTotal;
	Lattice->bBalanced = Settings.Lattice.bBalance21;
	Lattice->RefineCount = static_cast<int32>(Mesh.Field.RefineCells.size());

	JOULE_LOG(Display, Adaptive, "Lattice: tree %.1f ms (%hs)", JOULE::MsBetween(TimeStart, JOULE::FClock::now()), bTreeExact ? "REUSED" : "rebuilt");

	return Lattice;
}

const JOULE::FFieldLattice& JOULE::GetOrBuildLattice(FMesh& Mesh)
{
	const FJOULEConfig& Settings = BuildConfig(Mesh);
	std::shared_ptr<const FFieldLattice>& Lattice = Mesh.Field.Lattice;

	const bool bKnobsStale = Lattice && (Lattice->Tau != Settings.Lattice.Tau || Lattice->ErrFloor != Settings.Lattice.ErrFloor
		|| Lattice->NormDeg != Settings.Lattice.MaxNormalDeg || Lattice->Patience != Settings.Lattice.Patience
		|| Lattice->MaxDepthKnob != Settings.Lattice.MaxDepth || Lattice->MinTri != Settings.Lattice.MinTri
		|| Lattice->ForceDepth != Settings.Lattice.ForceDepth || Lattice->SampleTotal != Settings.Lattice.SampleTotal
		|| Lattice->bBalanced != Settings.Lattice.bBalance21
		|| Lattice->RefineCount != static_cast<int32>(Mesh.Field.RefineCells.size()));

	if (!Lattice || Lattice->Res != Mesh.Field.Res || bKnobsStale)
	{
		Lattice = BuildFieldLattice(Mesh);
	}

	return *Lattice;
}

static std::vector<JOULE::FLeaf> BuildWorkingLeaves(const JOULE::FFieldLattice& Skeleton)
{
	std::vector<JOULE::FLeaf> Leaves;
	Leaves.reserve(Skeleton.Leaves.size());

	for (const std::array<int32, 4>& Cell : Skeleton.Leaves)
	{
		JOULE::FLeaf Leaf;
		Leaf.Depth = Cell[0];
		for (int32 k = 0; k < 3; ++k)
		{
			Leaf.I[k] = Cell[k + 1];
		}

		Leaves.push_back(std::move(Leaf));
	}

	return Leaves;
}

static std::vector<JOULE::Vec3> BuildTriCentroids(const JOULE::MatX& VRest, const JOULE::MatXi& F, int32 FaceCount)
{
	std::vector<JOULE::Vec3> TriCentroids(FaceCount);
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		TriCentroids[Tri] = (VRest.row(F(Tri, 0)) + VRest.row(F(Tri, 1)) + VRest.row(F(Tri, 2))).transpose() / 3.0;
	}

	return TriCentroids;
}

static std::vector<int32> BuildVertIncidentTri(const JOULE::MatXi& F, int32 VertCount, int32 FaceCount)
{
	std::vector<int32> VertIncidentTri(VertCount, -1);
	for (int32 Tri = FaceCount - 1; Tri >= 0; --Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			VertIncidentTri[F(Tri, k)] = Tri;
		}
	}

	return VertIncidentTri;
}

static std::vector<JOULE::FFieldSample> BuildQuadratureSamples(const JOULE::MatX& VRest, const JOULE::MatXi& F, int32 TotalSamples)
{
	JOULE::FFieldSampleConfig SampleConfig;
	SampleConfig.TotalSamples = TotalSamples;
	return JOULE::BuildFieldSamples(VRest, F, SampleConfig);
}

static void ResolveVertexLeaves(const JOULE::FMesh& Mesh, const JOULE::MatX& VRest, int32 VertCount,
	const std::unordered_map<uint64, int32>& CellLeaf, int32 FineDepth, const JOULE::Vec3& PMin, double Scale, int32 Res,
	const std::vector<JOULE::Vec3>& TriCentroids, const std::vector<int32>& VertIncidentTri,
	std::vector<int32>& VertLeaf, int32& OverrideReadCount, int32& OverrideNoTriCount,
	int32& StrandedCount, int32& UnrescuedCount)
{
	for (int32 Vert = 0; Vert < VertCount; ++Vert)
	{
		if (Mesh.Field.VoxOverride.count(Vert) > 0 && VertIncidentTri[Vert] >= 0)
		{
			const int32 OverrideLeaf = JOULE::LeafAtPoint(CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids[VertIncidentTri[Vert]]);
			if (OverrideLeaf >= 0)
			{
				VertLeaf[Vert] = OverrideLeaf;
				++OverrideReadCount;
				continue;
			}

			// Centroid outside the tree -> coverage is broken; fall back to the position.
			++OverrideNoTriCount;
		}

		VertLeaf[Vert] = JOULE::ResolveLeaf(CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids,
		                             VRest.row(Vert).transpose(), VertIncidentTri[Vert], StrandedCount, UnrescuedCount);
	}
}

static void ResolveElementLeaves(const std::vector<JOULE::FFieldSample>& Samples, int32 ElemCount, int32 FaceCount,
	const std::unordered_map<uint64, int32>& CellLeaf, int32 FineDepth, const JOULE::Vec3& PMin, double Scale, int32 Res,
	const std::vector<JOULE::Vec3>& TriCentroids, std::vector<JOULE::Vec3>& ElemPoints, std::vector<int32>& ElemLeaf,
	int32& StrandedCount, int32& UnrescuedCount)
{
	for (int32 Elem = 0; Elem < ElemCount; ++Elem)
	{
		ElemPoints[Elem] = (ElemCount == FaceCount) ? TriCentroids[Samples[Elem].Tri] : Samples[Elem].Pos;
		ElemLeaf[Elem] = JOULE::ResolveLeaf(CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids,
		                             ElemPoints[Elem], Samples[Elem].Tri, StrandedCount, UnrescuedCount);
	}
}

static std::vector<std::vector<int32>> BuildLeafTris(int32 FaceCount, int32 LeafCount,
	const std::vector<JOULE::Vec3>& TriCentroids, const std::unordered_map<uint64, int32>& CellLeaf,
	const JOULE::Vec3& PMin, double FineWidth, int32 FineDepth)
{
	std::vector<std::vector<int32>> LeafTris(LeafCount);

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const JOULE::Vec3& Centroid = TriCentroids[Tri];
		const int32 CellX = static_cast<int32>(std::floor((Centroid(0) - PMin(0)) / FineWidth));
		const int32 CellY = static_cast<int32>(std::floor((Centroid(1) - PMin(1)) / FineWidth));
		const int32 CellZ = static_cast<int32>(std::floor((Centroid(2) - PMin(2)) / FineWidth));
		const int32 Leaf = JOULE::FFieldLattice::LeafAtFineCell(CellLeaf, FineDepth, CellX, CellY, CellZ);

		if (Leaf >= 0)
		{
			LeafTris[Leaf].push_back(Tri);
		}
	}

	return LeafTris;
}

struct FLeafTriHit
{
	/** Leaf the triangle overlaps */
	int32 Leaf = -1;

	/** Overlapping triangle */
	int32 Tri = -1;
};

static void CollectLeafSurfaceHits(const JOULE::MatX& VRest, const JOULE::MatXi& F, int32 Tri,
	const std::vector<JOULE::FLeaf>& Leaves, const std::unordered_map<uint64, int32>& CellLeaf,
	const JOULE::Vec3& PMin, double RootWidth, double FineWidth, int32 FineDepth,
	std::vector<JOULE::Vec3>& Clip, std::vector<FLeafTriHit>& OutHits)
{
	const int32 FineCells = 1 << FineDepth;
	const JOULE::Vec3 A = VRest.row(F(Tri, 0)).transpose();
	const JOULE::Vec3 B = VRest.row(F(Tri, 1)).transpose();
	const JOULE::Vec3 C = VRest.row(F(Tri, 2)).transpose();
	const JOULE::Vec3 TriLo = A.cwiseMin(B).cwiseMin(C);
	const JOULE::Vec3 TriHi = A.cwiseMax(B).cwiseMax(C);

	int32 CellLo[3];
	int32 CellHi[3];
	for (int32 k = 0; k < 3; ++k)
	{
		CellLo[k] = std::min(FineCells - 1, std::max(0, static_cast<int32>(std::floor((TriLo(k) - PMin(k)) / FineWidth))));
		CellHi[k] = std::min(FineCells - 1, std::max(0, static_cast<int32>(std::floor((TriHi(k) - PMin(k)) / FineWidth))));
	}

	std::set<int32> Seen;
	for (int32 X = CellLo[0]; X <= CellHi[0]; ++X)
	{
		for (int32 Y = CellLo[1]; Y <= CellHi[1]; ++Y)
		{
			for (int32 Z = CellLo[2]; Z <= CellHi[2]; ++Z)
			{
				const int32 Leaf = JOULE::FFieldLattice::LeafAtFineCell(CellLeaf, FineDepth, X, Y, Z);
				if (Leaf < 0 || !Seen.insert(Leaf).second)
				{
					continue;
				}

				JOULE::Vec3 Lo;
				JOULE::Vec3 Hi;
				JOULE::CellBox(PMin, RootWidth, Leaves[Leaf].Depth, Leaves[Leaf].I, Lo, Hi);
				Clip.clear();
				JOULE::Geometry::ClipTriangleToVoxel(A, B, C, Lo, Hi, Clip);
				if (Clip.size() >= 3)
				{
					OutHits.push_back({Leaf, Tri});
				}
			}
		}
	}
}

static std::vector<std::vector<int32>> BuildLeafSurfaceTris(const JOULE::MatX& VRest, const JOULE::MatXi& F, int32 FaceCount,
	const std::vector<JOULE::FLeaf>& Leaves, const std::unordered_map<uint64, int32>& CellLeaf,
	const JOULE::Vec3& PMin, double RootWidth, double FineWidth, int32 FineDepth)
{
	// Every leaf a triangle overlaps: the fine cells of its bounding box name the candidates, the clip confirms them
	const int32 ChunkCount = (FaceCount + GLeafSurfaceTriChunk - 1) / GLeafSurfaceTriChunk;
	std::vector<std::vector<FLeafTriHit>> ChunkHits(ChunkCount);

	ParallelFor(ChunkCount, [&VRest, &F, &Leaves, &CellLeaf, &PMin, RootWidth, FineWidth, FineDepth, FaceCount, &ChunkHits](int32 Chunk)
	{
		std::vector<JOULE::Vec3> Clip;
		const int32 End = std::min(FaceCount, (Chunk + 1) * GLeafSurfaceTriChunk);
		for (int32 Tri = Chunk * GLeafSurfaceTriChunk; Tri < End; ++Tri)
		{
			CollectLeafSurfaceHits(VRest, F, Tri, Leaves, CellLeaf, PMin, RootWidth, FineWidth, FineDepth, Clip, ChunkHits[Chunk]);
		}
	});

	// Leaf lists in triangle order, as the serial sweep produced them
	std::vector<std::vector<int32>> LeafTris(Leaves.size());
	for (const std::vector<FLeafTriHit>& Hits : ChunkHits)
	{
		for (const FLeafTriHit& Hit : Hits)
		{
			LeafTris[Hit.Leaf].push_back(Hit.Tri);
		}
	}

	return LeafTris;
}

// TODO: Remove
struct FWeldContext
{
	const JOULE::FMesh& Mesh;
	const JOULE::MatX& VRest;
	const JOULE::MatXi& F;
	const std::unordered_map<uint64, int32>& CellLeaf;
	const JOULE::FCutSet& CutSet;
	const std::vector<std::vector<int32>>& LeafTris;
	const std::vector<std::vector<int32>>& LeafSurfaceTris;
	const JOULE::Vec3& PMin;
	double FineWidth;
	int32 FineDepth;
};

static std::set<int32> CollectLocalVerts(const FWeldContext& Weld, int32 Leaf, const JOULE::Vec3& CornerWorld)
{
	std::set<int32> Out;
	for (int32 Tri : Weld.LeafTris[Leaf])
	{
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 Vert = Weld.F(Tri, k);
			if ((Weld.VRest.row(Vert).transpose() - CornerWorld).cwiseAbs().maxCoeff() < JOULE::GWeldLocalCells * Weld.FineWidth)
			{
				Out.insert(Vert);
			}
		}
	}

	std::set<int32> Frontier = Out;
	for (int32 Ring = 0; Ring < JOULE::GWeldLocalRings; ++Ring)
	{
		std::set<int32> Next;
		for (int32 Vert : Frontier)
		{
			for (int32 Neighbor : Weld.Mesh.VNeighbor[Vert])
			{
				if (!Out.count(Neighbor))
				{
					Next.insert(Neighbor);
				}
			}
		}

		Out.insert(Next.begin(), Next.end());
		Frontier.swap(Next);
	}

	return Out;
}

static void CollectCornerPositions(const FWeldContext& Weld, int32 LeafCount, const std::vector<JOULE::FLeaf>& Leaves,
	std::vector<std::array<int32, 3>>& PositionCoords)
{
	std::unordered_set<uint64> PositionSeen;
	PositionSeen.reserve(LeafCount * 8);

	for (const JOULE::FLeaf& Leaf : Leaves)
	{
		const int32 Shift = Weld.FineDepth - Leaf.Depth;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			int32 Coord[3];
			for (int32 k = 0; k < 3; ++k)
			{
				Coord[k] = (Leaf.I[k] + JOULE::GCornerOffsets[Corner][k]) << Shift;
			}

			if (PositionSeen.insert(JOULE::NodeKey(Coord[0], Coord[1], Coord[2])).second)
			{
				PositionCoords.push_back({Coord[0], Coord[1], Coord[2]});
			}
		}
	}
}

static void ApplyRimCompletion(const FWeldContext& Weld, const int32 P[3], bool bAxisRimSevered[3])
{
	if (JOULE::BuildConfig(Weld.Mesh).Lattice.bWeldRimComplete)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int32 U = (Axis + 1) % 3;
			const int32 V = (Axis + 2) % 3;
			for (int32 Quadrant = 0; Quadrant < 4 && !bAxisRimSevered[Axis]; ++Quadrant)
			{
				int32 Face[3] = {};
				Face[Axis] = P[Axis];
				Face[U] = P[U] - (Quadrant & 1);
				Face[V] = P[V] - ((Quadrant >> 1) & 1);
				if (Face[U] < 0 || Face[V] < 0)
				{
					// Domain-edge corner: no cell, so no recordable face.
					continue;
				}

				bAxisRimSevered[Axis] = Weld.CutSet.IsCut(Weld.FineDepth, Axis, Face);
			}
		}
	}
}

struct FVertUnionFind
{
	/** Parent per mesh vertex, -1 while untouched */
	std::vector<int32> Parent;

	/** Vertices touched since the last reset */
	std::vector<int32> Touched;
};

static void ResetVertUnionFind(FVertUnionFind& Verts)
{
	for (int32 Vert : Verts.Touched)
	{
		Verts.Parent[Vert] = -1;
	}
	Verts.Touched.clear();
}

static int32 FindVertRoot(FVertUnionFind& Verts, int32 Vert)
{
	if (Verts.Parent[Vert] < 0)
	{
		Verts.Parent[Vert] = Vert;
		Verts.Touched.push_back(Vert);

		return Vert;
	}

	int32 Root = Verts.Parent[Vert];
	while (Verts.Parent[Root] != Root)
	{
		Root = Verts.Parent[Root];
	}
	Verts.Parent[Vert] = Root;

	return Root;
}

static bool GroupOctantsByConnectivity(const FWeldContext& Weld, FVertUnionFind& Verts, const int32 OctantLeaf[8], int32 OutGroup[8])
{
	// Surface pieces within the block: vertices joined through the triangles the eight cells hold
	ResetVertUnionFind(Verts);
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (OctantLeaf[Octant] < 0)
		{
			continue;
		}

		for (int32 Tri : Weld.LeafSurfaceTris[OctantLeaf[Octant]])
		{
			for (int32 k = 0; k < 2; ++k)
			{
				const int32 RootA = FindVertRoot(Verts, Weld.F(Tri, k));
				const int32 RootB = FindVertRoot(Verts, Weld.F(Tri, k + 1));
				if (RootA != RootB)
				{
					Verts.Parent[RootA] = RootB;
				}
			}
		}
	}

	std::set<int32> Pieces[8];
	int32 Occupied = 0;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (OctantLeaf[Octant] < 0)
		{
			continue;
		}

		for (int32 Tri : Weld.LeafSurfaceTris[OctantLeaf[Octant]])
		{
			Pieces[Octant].insert(FindVertRoot(Verts, Weld.F(Tri, 0)));
		}
		Occupied += Pieces[Octant].empty() ? 0 : 1;
	}
	if (Occupied == 0)
	{
		return false;
	}

	// Octants sharing a piece are one group
	int32 Parents[8];
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		Parents[Octant] = Octant;
	}
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		for (int32 Other = Octant + 1; Other < 8; ++Other)
		{
			bool bShared = false;
			for (int32 Piece : Pieces[Octant])
			{
				bShared = bShared || Pieces[Other].count(Piece) > 0;
			}

			const int32 RootA = JOULE::FindOctantRoot(Parents, Octant);
			const int32 RootB = JOULE::FindOctantRoot(Parents, Other);
			if (bShared && RootA != RootB)
			{
				Parents[RootA] = RootB;
			}
		}
	}

	// An octant without surface follows the nearest octant that has some: face, then edge, then diagonal neighbour
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (!Pieces[Octant].empty())
		{
			continue;
		}

		int32 Nearest = -1;
		for (int32 Other = 0; Other < 8 && Nearest < 0; ++Other)
		{
			const int32 Delta = Octant ^ Other;
			if (!Pieces[Other].empty() && (Delta == 1 || Delta == 2 || Delta == 4))
			{
				Nearest = Other;
			}
		}
		for (int32 Other = 0; Other < 8 && Nearest < 0; ++Other)
		{
			const int32 Delta = Octant ^ Other;
			if (!Pieces[Other].empty() && (Delta == 3 || Delta == 5 || Delta == 6))
			{
				Nearest = Other;
			}
		}
		for (int32 Other = 0; Other < 8 && Nearest < 0; ++Other)
		{
			if (!Pieces[Other].empty())
			{
				Nearest = Other;
			}
		}

		const int32 RootA = JOULE::FindOctantRoot(Parents, Octant);
		const int32 RootB = JOULE::FindOctantRoot(Parents, Nearest);
		if (RootA != RootB)
		{
			Parents[RootA] = RootB;
		}
	}

	std::set<int32> Groups;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		OutGroup[Octant] = JOULE::FindOctantRoot(Parents, Octant);
		if (OctantLeaf[Octant] >= 0)
		{
			Groups.insert(OutGroup[Octant]);
		}
	}

	return Groups.size() > 1;
}

static bool UnionFaceAdjacentOctants(const FWeldContext& Weld, const int32 P[3], const int32 OctantLeaf[8],
	const bool bAxisRimSevered[3], const int32* Group, int32 Parents[8])
{
	bool bCutIncident = false;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (OctantLeaf[Octant] < 0)
		{
			continue;
		}

		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int32 Bit = 4 >> Axis;
			if (Octant & Bit)
			{
				// Walk each lo->hi pair once.
				continue;
			}

			const int32 HiOctant = Octant | Bit;
			if (OctantLeaf[HiOctant] < 0)
			{
				continue;
			}

			// The shared face is the LO-side face of the HI cell, so its plane coord is P[Axis].
			const int32 Face[3] = {P[0] + ((HiOctant & 4) ? 0 : -1), P[1] + ((HiOctant & 2) ? 0 : -1),
			                       P[2] + ((HiOctant & 1) ? 0 : -1)};
			if (bAxisRimSevered[Axis] || Weld.CutSet.IsCut(Weld.FineDepth, Axis, Face))
			{
				bCutIncident = true;
				continue;
			}

			// Unconnected surface on the two sides of the face
			if (Group && Group[Octant] != Group[HiOctant])
			{
				bCutIncident = true;
				continue;
			}

			const int32 RootLo = JOULE::FindOctantRoot(Parents, Octant);
			const int32 RootHi = JOULE::FindOctantRoot(Parents, HiOctant);
			if (RootLo != RootHi)
			{
				Parents[RootLo] = RootHi;
			}
		}
	}

	return bCutIncident;
}

static void UnionDiagonalProvenance(const FWeldContext& Weld, const int32 P[3], const int32 OctantLeaf[8], const int32* Group, int32 Parents[8])
{
	JOULE::Vec3 CornerWorld;
	for (int32 k = 0; k < 3; ++k)
	{
		CornerWorld(k) = Weld.PMin(k) + P[k] * Weld.FineWidth;
	}

	std::map<int32, std::set<int32>> ProvenanceCache;

	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		const int32 LeafA = OctantLeaf[Octant];
		if (LeafA < 0)
		{
			continue;
		}

		for (int32 Other = Octant + 1; Other < 8; ++Other)
		{
			const int32 LeafB = OctantLeaf[Other];
			const int32 Delta = Octant ^ Other;
			if (LeafB < 0 || Delta == 1 || Delta == 2 || Delta == 4)
			{
				// Absent, or face-adjacent (handled above).
				continue;
			}

			if (Group && Group[Octant] != Group[Other])
			{
				continue;
			}

			const int32 RootA = JOULE::FindOctantRoot(Parents, Octant);
			const int32 RootB = JOULE::FindOctantRoot(Parents, Other);
			if (RootA == RootB)
			{
				continue;
			}

			if (LeafA != LeafB)
			{
				if (!ProvenanceCache.count(LeafA))
				{
					ProvenanceCache.emplace(LeafA, CollectLocalVerts(Weld, LeafA, CornerWorld));
				}

				if (!ProvenanceCache.count(LeafB))
				{
					ProvenanceCache.emplace(LeafB, CollectLocalVerts(Weld, LeafB, CornerWorld));
				}

				const std::set<int32>& VertsA = ProvenanceCache.at(LeafA);
				const std::set<int32>& VertsB = ProvenanceCache.at(LeafB);
				if (!VertsA.empty() && !VertsB.empty())
				{
					bool bShared = false;
					for (int32 Vert : VertsA)
					{
						if (VertsB.count(Vert))
						{
							bShared = true;
							break;
						}
					}

					if (!bShared)
					{
						// Two local sheets, no voucher: never wormhole.
						continue;
					}
				}
			}

			Parents[RootA] = RootB;
		}
	}
}

static void AssignComponentSlots(const FWeldContext& Weld, const int32 P[3], const int32 OctantLeaf[8], int32 Parents[8],
	std::vector<JOULE::FLeaf>& Leaves, std::vector<std::array<int32, 3>>& NodeCoords,
	std::vector<std::vector<int32>>& NodeLeaves)
{
	int32 ComponentNode[8];
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		ComponentNode[Octant] = -1;
	}

	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		int32 Corner = 0;
		if (OctantLeaf[Octant] < 0 || !JOULE::CornerOfLeaf(Leaves[OctantLeaf[Octant]], Weld.FineDepth, P, Corner))
		{
			continue;
		}

		const int32 Root = JOULE::FindOctantRoot(Parents, Octant);
		if (ComponentNode[Root] < 0)
		{
			ComponentNode[Root] = static_cast<int32>(NodeCoords.size());
			NodeCoords.push_back({P[0], P[1], P[2]});
			NodeLeaves.emplace_back();
		}

		Leaves[OctantLeaf[Octant]].Corner[Corner] = ComponentNode[Root];
	}

	// Every leaf in the component -- hanging ones included -- is a candidate coarsest leaf.
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (OctantLeaf[Octant] < 0)
		{
			continue;
		}

		const int32 Root = JOULE::FindOctantRoot(Parents, Octant);
		if (ComponentNode[Root] >= 0)
		{
			NodeLeaves[ComponentNode[Root]].push_back(OctantLeaf[Octant]);
		}
	}
}

struct FWeldCorner
{
	/** Leaf in each of the eight cells around the position */
	int32 OctantLeaf[8];

	/** Octant union-find after the face, rim and provenance unions */
	int32 Parents[8];

	/** Unconnected surface pieces kept the octants on separate slots */
	bool bGrouped = false;
};

static void ResolveWeldCorner(const FWeldContext& Weld, FVertUnionFind& Verts, bool bConnectivity,
	const std::array<int32, 3>& Position, FWeldCorner& Out)
{
	const int32 P[3] = {Position[0], Position[1], Position[2]};

	// Octant o: bit (4>>axis) clear = the cell BELOW the position on that axis, set = above.
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		Out.OctantLeaf[Octant] = JOULE::FFieldLattice::LeafAtFineCell(Weld.CellLeaf, Weld.FineDepth,
		                                                       P[0] + ((Octant & 4) ? 0 : -1),
		                                                       P[1] + ((Octant & 2) ? 0 : -1),
		                                                       P[2] + ((Octant & 1) ? 0 : -1));
	}

	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		Out.Parents[Octant] = Octant;
	}

	bool bAxisRimSevered[3] = {false, false, false};
	ApplyRimCompletion(Weld, P, bAxisRimSevered);

	// Unconnected surface pieces around the corner keep their cells on separate slots
	int32 Group[8];
	Out.bGrouped = bConnectivity && GroupOctantsByConnectivity(Weld, Verts, Out.OctantLeaf, Group);

	const bool bCutIncident = UnionFaceAdjacentOctants(Weld, P, Out.OctantLeaf, bAxisRimSevered, Out.bGrouped ? Group : nullptr, Out.Parents);

	if (!bCutIncident)
	{
		UnionDiagonalProvenance(Weld, P, Out.OctantLeaf, Out.bGrouped ? Group : nullptr, Out.Parents);
	}
}

static void WeldCornerSlots(const FWeldContext& Weld, int32 LeafCount, std::vector<JOULE::FLeaf>& Leaves,
	std::vector<std::array<int32, 3>>& NodeCoords, std::vector<std::vector<int32>>& NodeLeaves, int32& OutConnectivitySplits)
{
	std::vector<std::array<int32, 3>> PositionCoords;
	CollectCornerPositions(Weld, LeafCount, Leaves, PositionCoords);

	const bool bConnectivity = JOULE::BuildConfig(Weld.Mesh).Lattice.bWeldConnectivity;
	const int32 PositionCount = static_cast<int32>(PositionCoords.size());
	const int32 VertCount = static_cast<int32>(Weld.VRest.rows());
	const int32 ChunkCount = (PositionCount + GWeldPositionChunk - 1) / GWeldPositionChunk;

	// Every corner resolves its octant components on its own
	std::vector<FWeldCorner> Corners(PositionCount);
	ParallelFor(ChunkCount, [&Weld, &PositionCoords, &Corners, bConnectivity, PositionCount, VertCount](int32 Chunk)
	{
		FVertUnionFind Verts;
		Verts.Parent.assign(VertCount, -1);

		const int32 End = std::min(PositionCount, (Chunk + 1) * GWeldPositionChunk);
		for (int32 Position = Chunk * GWeldPositionChunk; Position < End; ++Position)
		{
			ResolveWeldCorner(Weld, Verts, bConnectivity, PositionCoords[Position], Corners[Position]);
		}
	});

	// Slot ids follow in position order
	OutConnectivitySplits = 0;
	for (int32 Position = 0; Position < PositionCount; ++Position)
	{
		const int32 P[3] = {PositionCoords[Position][0], PositionCoords[Position][1], PositionCoords[Position][2]};
		FWeldCorner& Corner = Corners[Position];
		OutConnectivitySplits += Corner.bGrouped ? 1 : 0;
		AssignComponentSlots(Weld, P, Corner.OctantLeaf, Corner.Parents, Leaves, NodeCoords, NodeLeaves);
	}
}

static void ClassifyHangingNodes(int32 SlotCount, int32 FineDepth, const std::vector<std::array<int32, 3>>& NodeCoords,
	const std::vector<std::vector<int32>>& NodeLeaves, const std::vector<JOULE::FLeaf>& Leaves,
	std::vector<JOULE::FProlongRow>& RawRows, std::vector<char>& IsMaster)
{
	for (int32 Node = 0; Node < SlotCount; ++Node)
	{
		const int32 X = NodeCoords[Node][0];
		const int32 Y = NodeCoords[Node][1];
		const int32 Z = NodeCoords[Node][2];

		int32 CoarsestLeaf = -1;
		int32 CoarsestDepth = FineDepth + 1;
		for (int32 Leaf : NodeLeaves[Node])
		{
			if (Leaves[Leaf].Depth < CoarsestDepth)
			{
				CoarsestDepth = Leaves[Leaf].Depth;
				CoarsestLeaf = Leaf;
			}
		}

		if (CoarsestLeaf < 0)
		{
			// Isolated (shouldn't happen) -> leave as master.
			continue;
		}

		const JOULE::FLeaf& Owner = Leaves[CoarsestLeaf];
		const int32 Shift = FineDepth - Owner.Depth;
		const int32 Width = 1 << Shift;

		// Owner's corner-0 finest coords + which of the owner's faces/edges the node lies on.
		const int32 Base[3] = {Owner.I[0] << Shift, Owner.I[1] << Shift, Owner.I[2] << Shift};

		// Node coords local to the owner, in [0, Width].
		const int32 Local[3] = {X - Base[0], Y - Base[1], Z - Base[2]};

		int32 OnLo[3];
		int32 OnHi[3];
		int32 InteriorAxes = 0;
		double Frac[3];

		for (int32 k = 0; k < 3; ++k)
		{
			OnLo[k] = (Local[k] == 0);
			OnHi[k] = (Local[k] == Width);
			Frac[k] = static_cast<double>(Local[k]) / Width;
			if (!OnLo[k] && !OnHi[k])
			{
				++InteriorAxes;
			}
		}

		if (InteriorAxes == 0)
		{
			// A corner of the owner -> master.
			continue;
		}

		// Hanging: bilinear/linear over the owner's corners on the incident face/edge.
		IsMaster[Node] = 0;
		JOULE::FProlongRow& Row = RawRows[Node];

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			double Weight = 1.0;
			bool bContributes = true;
			for (int32 k = 0; k < 3; ++k)
			{
				if (OnLo[k])
				{
					if (JOULE::GCornerOffsets[Corner][k] != 0)
					{
						bContributes = false;
						break;
					}
				}
				else if (OnHi[k])
				{
					if (JOULE::GCornerOffsets[Corner][k] != 1)
					{
						bContributes = false;
						break;
					}
				}
				else
				{
					// Interior axis -> interpolate.
					Weight *= (JOULE::GCornerOffsets[Corner][k] ? Frac[k] : 1.0 - Frac[k]);
				}
			}

			if (!bContributes || Weight == 0.0)
			{
				continue;
			}

			Row.Master.push_back(Owner.Corner[Corner]);
			Row.Weight.push_back(Weight);
		}
	}
}

static JOULE::FProlongation BuildProlongation(int32 SlotCount, const std::vector<JOULE::FProlongRow>& RawRows,
	const std::vector<char>& IsMaster, std::vector<int32>& MasterIds, int32& MasterCount)
{
	for (int32 Node = 0; Node < SlotCount; ++Node)
	{
		if (IsMaster[Node])
		{
			MasterIds[Node] = MasterCount++;
		}
	}

	JOULE::FProlongation Prolong;
	Prolong.NumSlots = SlotCount;
	Prolong.NumMasters = MasterCount;
	Prolong.RowPtr.assign(SlotCount + 1, 0);

	std::vector<std::unordered_map<int32, double>> Resolved(SlotCount);

	for (int32 Node = 0; Node < SlotCount; ++Node)
	{
		const std::unordered_map<int32, double>& Row = JOULE::ResolveMasters(Node, RawRows, IsMaster, MasterIds, Resolved);
		Prolong.RowPtr[Node] = static_cast<int32>(Prolong.Master.size());

		for (const auto& [MasterDof, MasterWeight] : Row)
		{
			Prolong.Master.push_back(MasterDof);
			Prolong.Weight.push_back(MasterWeight);
		}
	}

	Prolong.RowPtr[SlotCount] = static_cast<int32>(Prolong.Master.size());

	return Prolong;
}

static void LogCouplingDiagnostics(const JOULE::FCutSet& CutSet, int32 Res, int32 SlotCount, int32 MasterCount)
{
	int32 CutsDeepCount = 0;

	for (const JOULE::FCutFace& Face : CutSet.All())
	{
		if (Face.Depth > JOULE::DepthOfRes(Res))
		{
			++CutsDeepCount;
		}
	}

	JOULE_LOG(Display, Adaptive, "Coupling: slots=%d masters=%d hanging=%d cuts=%d(deep=%d)",
		SlotCount, MasterCount, SlotCount - MasterCount, CutSet.Num(), CutsDeepCount);
}

static void FillSlotPositions(JOULE::FAdaptiveGrid& Out, const JOULE::Vec3& PMin, double RootWidth, int32 FineDepth,
	int32 SlotCount, int32 MasterCount, const std::vector<std::array<int32, 3>>& NodeCoords,
	const std::vector<int32>& MasterIds)
{
	const double FinestCellWidth = RootWidth / static_cast<double>(int64(1) << FineDepth);
	Out.SlotPos = JOULE::MatX::Zero(SlotCount, 3);
	Out.MasterPos = JOULE::MatX::Zero(MasterCount, 3);

	for (int32 Node = 0; Node < SlotCount; ++Node)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			Out.SlotPos(Node, k) = PMin(k) + NodeCoords[Node][k] * FinestCellWidth;
		}

		if (MasterIds[Node] >= 0)
		{
			Out.MasterPos.row(MasterIds[Node]) = Out.SlotPos.row(Node);
		}
	}
}

static void FillLeafBoxes(JOULE::FAdaptiveGrid& Out, const JOULE::Vec3& PMin, double RootWidth, int32 LeafCount,
	int32 FineDepth, const std::vector<JOULE::FLeaf>& Leaves)
{
	Out.LeafBox = JOULE::MatX::Zero(LeafCount, 6);
	Out.LeafDepth = JOULE::VecXi::Zero(LeafCount);
	Out.LeafI = JOULE::MatXi::Zero(LeafCount, 3);
	Out.LatticeDepth = FineDepth;

	// TEMP (cut-decoupling study).
	Out.LeafCorner = JOULE::MatXi::Constant(LeafCount, 8, -1);

	for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
	{
		JOULE::Vec3 LeafLo;
		JOULE::Vec3 LeafHi;
		JOULE::CellBox(PMin, RootWidth, Leaves[Leaf].Depth, Leaves[Leaf].I, LeafLo, LeafHi);

		for (int32 k = 0; k < 3; ++k)
		{
			Out.LeafBox(Leaf, k) = LeafLo(k);
			Out.LeafBox(Leaf, k + 3) = LeafHi(k);
		}

		Out.LeafDepth(Leaf) = Leaves[Leaf].Depth;

		for (int32 k = 0; k < 3; ++k)
		{
			Out.LeafI(Leaf, k) = Leaves[Leaf].I[k];
		}

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Out.LeafCorner(Leaf, Corner) = Leaves[Leaf].Corner[Corner];
		}
	}
}

static void FillVertexBinding(JOULE::FAdaptiveGrid& Out, const JOULE::MatX& VRest, const JOULE::Vec3& PMin,
	double RootWidth, int32 VertCount, const std::vector<JOULE::FLeaf>& Leaves, const std::vector<int32>& VertLeaf)
{
	Out.FracVert = JOULE::MatX::Zero(VertCount, 3);
	Out.VDof = JOULE::MatXi::Zero(VertCount, 8);

	for (int32 Vert = 0; Vert < VertCount; ++Vert)
	{
		const JOULE::Vec3 P = VRest.row(Vert).transpose();
		const JOULE::FLeaf& Leaf = Leaves[VertLeaf[Vert]];
		JOULE::Vec3 LeafLo;
		JOULE::Vec3 LeafHi;
		JOULE::CellBox(PMin, RootWidth, Leaf.Depth, Leaf.I, LeafLo, LeafHi);
		const JOULE::Vec3 Width = (LeafHi - LeafLo).cwiseMax(1e-30);

		for (int32 k = 0; k < 3; ++k)
		{
			Out.FracVert(Vert, k) = std::min(1.0, std::max(0.0, (P(k) - LeafLo(k)) / Width(k)));
		}

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Out.VDof(Vert, Corner) = Leaf.Corner[Corner];
		}
	}
}

static void AllocateElementOperators(JOULE::FAdaptiveGrid& Out, int32 ElemCount, double Scale)
{
	Out.NumElems = ElemCount;
	Out.ElemTri = JOULE::VecXi::Zero(ElemCount);
	Out.ElemPos = JOULE::MatX::Zero(ElemCount, 3);
	Out.CornerIdx = JOULE::MatXi::Zero(ElemCount, 8);
	Out.ElemFrac = JOULE::MatX::Zero(ElemCount, 3);
	Out.ElemBary = JOULE::MatX::Zero(ElemCount, 3);
	Out.GMat.resize(ElemCount);
	Out.Nu = JOULE::MatX::Zero(ElemCount, 3);
	Out.Area = JOULE::VecX::Zero(ElemCount);
	Out.R = JOULE::VecX::Constant(ElemCount, 1.0 / (Scale * Scale));
}

struct FLipAudit
{
	int32 GroupCount = 0;
	int32 SeparatedCount = 0;
	int32 DecoupledCount = 0;
	int32 WeldedFaceCount = 0;
	int32 SharedEdgeCount = 0;
	int32 SharedCornerCount = 0;
};

static FLipAudit AuditLipSeparation(const JOULE::FMesh& Mesh, const JOULE::MatX& VRest, int32 VertCount,
	const std::vector<int32>& VertLeaf, const JOULE::FAdaptiveGrid& Out)
{
	FLipAudit Lips;

	std::map<std::array<double, 3>, std::vector<int32>> GroupsByPosition;

	for (const auto& [Vert, OverrideCell] : Mesh.Field.VoxOverride)
	{
		if (Vert >= 0 && Vert < VertCount)
		{
			GroupsByPosition[{VRest(Vert, 0), VRest(Vert, 1), VRest(Vert, 2)}].push_back(Vert);
		}
	}

	for (const auto& [GroupPos, GroupVerts] : GroupsByPosition)
	{
		if (GroupVerts.size() < 2)
		{
			continue;
		}

		++Lips.GroupCount;

		std::set<int32> GroupLeaves;
		for (int32 Vert : GroupVerts)
		{
			GroupLeaves.insert(VertLeaf[Vert]);
		}

		if (GroupLeaves.size() == GroupVerts.size())
		{
			++Lips.SeparatedCount;
		}

		int32 MaxShared = 0;

		for (size_t i = 0; i < GroupVerts.size(); ++i)
		{
			for (size_t j = i + 1; j < GroupVerts.size(); ++j)
			{
				int32 Shared = 0;
				for (int32 CornerA = 0; CornerA < 8; ++CornerA)
				{
					for (int32 CornerB = 0; CornerB < 8; ++CornerB)
					{
						if (Out.VDof(GroupVerts[i], CornerA) == Out.VDof(GroupVerts[j], CornerB))
						{
							++Shared;
							break;
						}
					}
				}

				MaxShared = std::max(MaxShared, Shared);
			}
		}

		if (MaxShared == 0)
		{
			++Lips.DecoupledCount;
		}
		else if (MaxShared >= 4)
		{
			++Lips.WeldedFaceCount;
		}
		else if (MaxShared >= 2)
		{
			++Lips.SharedEdgeCount;
		}
		else
		{
			++Lips.SharedCornerCount;
		}
	}

	return Lips;
}

static void LogQuadratureDiagnostics(const JOULE::FAdaptiveGrid& Out, int32 FaceCount, int32 FieldSamplesTotal,
	int32 OverrideReadCount, int32 OverrideNoTriCount, const FLipAudit& Lips, int32 StrandedCount,
	int32 VertCount, int32 ElemCount, int32 UnrescuedCount)
{
	JOULE_LOG(Display, Adaptive, "Quadrature: elems=%d faces=%d budget=%d | overrides %d read (%d no tri) | LIPS %d/%d separated %d decoupled (%d welded-face, %d staircase-edge, %d staircase-corner) | STRANDED %d of %d (unrescued %d)",
		Out.NumElems, FaceCount, FieldSamplesTotal, OverrideReadCount, OverrideNoTriCount,
		Lips.SeparatedCount, Lips.GroupCount, Lips.DecoupledCount,
		Lips.WeldedFaceCount, Lips.SharedEdgeCount, Lips.SharedCornerCount,
		StrandedCount, VertCount + ElemCount, UnrescuedCount);
}

JOULE::FAdaptiveGrid JOULE::BuildAdaptiveGrid(FMesh& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BuildAdaptiveGrid);

	const FClock::time_point TimeStart = FClock::now();
	FClock::time_point TimeWeld{};
	FClock::time_point TimeProlong{};

	const FJOULEConfig& Settings = BuildConfig(Mesh);

	const MatX& VRest     = Mesh.VRest;
	const MatXi& F        = Mesh.F;
	const int32 VertCount = Mesh.NumVerts();
	const int32 FaceCount = Mesh.NumFaces();

	const FFieldLattice& Skeleton = GetOrBuildLattice(Mesh);
	const Vec3 PMin         = Skeleton.PMin;
	const double Scale      = Skeleton.Scale;
	const int32 Res         = Skeleton.Res;
	const double RootWidth  = Skeleton.RootWidth;
	const int32 LeafCount   = Skeleton.NumLeaves;
	const int32 DeepestLeaf = Skeleton.DeepestLeaf;
	const std::unordered_map<uint64, int32>& CellLeaf = Skeleton.CellLeaf;

	std::vector<FLeaf> Leaves = BuildWorkingLeaves(Skeleton);

	const std::vector<Vec3> TriCentroids = BuildTriCentroids(VRest, F, FaceCount);

	const int32 FineDepth = std::max(DeepestLeaf, Mesh.Field.Cuts.MaxDepth());

	int32 StrandedCount  = 0;
	int32 UnrescuedCount = 0;

	const std::vector<int32> VertIncidentTri = BuildVertIncidentTri(F, VertCount, FaceCount);

	std::vector<FFieldSample> Samples = BuildQuadratureSamples(VRest, F, Settings.Lattice.FieldSamplesTotal);
	int32 ElemCount = static_cast<int32>(Samples.size());

	std::vector<Vec3> ElemPoints(ElemCount);
	std::vector<int32> ElemLeaf(ElemCount);
	std::vector<int32> VertLeaf(VertCount);

	int32 OverrideReadCount  = 0;
	int32 OverrideNoTriCount = 0;

	ResolveVertexLeaves(Mesh, VRest, VertCount, CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids,
		VertIncidentTri, VertLeaf, OverrideReadCount, OverrideNoTriCount, StrandedCount, UnrescuedCount);

	ResolveElementLeaves(Samples, ElemCount, FaceCount, CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids,
		ElemPoints, ElemLeaf, StrandedCount, UnrescuedCount);

	FLeafSurface LeafSurface;
	int32 SurfaceElemCount = ElemCount;
	if (Settings.Lattice.FieldSamplesTotal > 0 && Settings.Lattice.FieldSamplesLeafFloor > 0)
	{
		LeafSurface = ClipSurfaceToLeaves(VRest, F, Leaves, CellLeaf, DeepestLeaf, PMin, RootWidth);
		const FLeafQuadratureStats LeafQuadrature = TopUpLeafQuadrature(VRest, F, Leaves, LeafSurface,
			Settings.Lattice.FieldSamplesLeafFloor, GLeafQuadratureSeed, Samples, ElemLeaf, ElemPoints);
		ElemCount = static_cast<int32>(Samples.size());
		SurfaceElemCount = ElemCount;
		JOULE_LOG(Display, Adaptive, "Leaf quadrature: floor %d over %d surface leaf(s), %d below the floor, +%d sample(s) -> %d, clipped area %.6g",
			Settings.Lattice.FieldSamplesLeafFloor, LeafQuadrature.SurfaceLeaves, LeafQuadrature.LeavesBelowFloor, LeafQuadrature.Added, ElemCount, LeafQuadrature.ClippedArea);

		if (Settings.Lattice.FieldVolumeWeight > 0.0)
		{
			const FVolumeQuadratureStats Volume = AddVolumeQuadrature(VRest, F, Leaves, LeafSurface, PMin, RootWidth,
				Settings.Lattice.FieldVolumeWeight, Settings.Lattice.FieldVolumeCornerWeight, Settings.Lattice.FieldVolumeInset, Samples, ElemLeaf, ElemPoints);
			ElemCount = static_cast<int32>(Samples.size());
			JOULE_LOG(Display, Adaptive, "Volume quadrature: %d corner(s) in %d leaf(s) below weight %.3g at the surface samples, +%d sample(s) at weight %.2f -> %d",
				Volume.Corners, Volume.Leaves, Settings.Lattice.FieldVolumeCornerWeight, Volume.Added, Settings.Lattice.FieldVolumeWeight, ElemCount);
		}
	}

	FCutSet CollarCuts = Mesh.Field.Cuts;
	GrowCutCollar(Mesh, PMin, RootWidth, CollarCuts, nullptr);

	std::vector<char> LeafInsulated;
	if (!Mesh.Field.OffGridCutSegments.empty())
	{
		LeafInsulated.assign(LeafCount, 0);
		const double DeepWidth = RootWidth / static_cast<double>(1 << DeepestLeaf);

		const auto LeafOfPoint = [&CellLeaf, &PMin, RootWidth, DeepestLeaf](const Vec3& P) -> int32
		{
			int32 Cell[3];
			for (int32 k = 0; k < 3; ++k)
			{
				const double Q = (P(k) - PMin(k)) / RootWidth * static_cast<double>(1 << DeepestLeaf);
				Cell[k] = static_cast<int32>(std::floor(Q));
				if (Cell[k] < 0 || Cell[k] >= (1 << DeepestLeaf))
				{
					return -1;
				}
			}
			for (int32 Depth = DeepestLeaf; Depth >= 0; --Depth)
			{
				const int32 Shift = DeepestLeaf - Depth;
				const auto Found = CellLeaf.find(CellKey(Depth, Cell[0] >> Shift, Cell[1] >> Shift, Cell[2] >> Shift));
				if (Found != CellLeaf.end())
				{
					return Found->second;
				}
			}
			return -1;
		};

		int32 InsulatedCount = 0;
		for (const std::array<Vec3, 2>& Segment : Mesh.Field.OffGridCutSegments)
		{
			const Vec3 Delta = Segment[1] - Segment[0];
			const int32 Steps = std::min(256, 1 + static_cast<int32>(Delta.norm() / (0.25 * DeepWidth)));
			for (int32 Step = 0; Step <= Steps; ++Step)
			{
				const Vec3 P = Segment[0] + Delta * (static_cast<double>(Step) / static_cast<double>(Steps));
				const int32 Leaf = LeafOfPoint(P);
				if (Leaf >= 0 && !LeafInsulated[Leaf])
				{
					LeafInsulated[Leaf] = 1;
					++InsulatedCount;

					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						FCutFace Face;
						Face.Depth = Leaves[Leaf].Depth;
						Face.Axis = Axis;
						for (int32 k = 0; k < 3; ++k)
						{
							Face.I[k] = Leaves[Leaf].I[k];
						}
						CollarCuts.Add(Face);
						Face.I[Axis] += 1;
						CollarCuts.Add(Face);
					}
				}
			}
		}

		JOULE_LOG(Display, Adaptive, "Insulated %d leaf(s) (boxed out of weld + quadrature) for %d off-grid cut segment(s)",
			InsulatedCount, static_cast<int32>(Mesh.Field.OffGridCutSegments.size()));
	}

	const FCutSet& CutSet = CollarCuts;
	const double FineWidth = RootWidth / static_cast<double>(1 << FineDepth);

	const std::vector<std::vector<int32>> LeafTris = BuildLeafTris(FaceCount, LeafCount, TriCentroids, CellLeaf,
		PMin, FineWidth, FineDepth);

	const std::vector<std::vector<int32>> LeafSurfaceTris = Settings.Lattice.bWeldConnectivity
		? BuildLeafSurfaceTris(VRest, F, FaceCount, Leaves, CellLeaf, PMin, RootWidth, FineWidth, FineDepth)
		: std::vector<std::vector<int32>>(LeafCount);

	const FWeldContext Weld{Mesh, VRest, F, CellLeaf, CutSet, LeafTris, LeafSurfaceTris, PMin, FineWidth, FineDepth};

	// Finest-grid integer coords per node.
	std::vector<std::array<int32, 3>> NodeCoords;

	// Leaves incident to each node's component.
	std::vector<std::vector<int32>> NodeLeaves;

	int32 ConnectivitySplits = 0;
	WeldCornerSlots(Weld, LeafCount, Leaves, NodeCoords, NodeLeaves, ConnectivitySplits);
	if (Settings.Lattice.bWeldConnectivity)
	{
		JOULE_LOG(Display, Adaptive, "Connectivity weld: %d corner(s) meet unconnected surface pieces and keep them on separate slots", ConnectivitySplits);
	}

	const int32 SlotCount = static_cast<int32>(NodeCoords.size());
	TimeWeld = FClock::now();

	std::vector<FProlongRow> RawRows(SlotCount);
	std::vector<char> IsMaster(SlotCount, 1);

	ClassifyHangingNodes(SlotCount, FineDepth, NodeCoords, NodeLeaves, Leaves, RawRows, IsMaster);

	// Resolve to true masters (transitive), compact master ids, build P.
	std::vector<int32> MasterIds(SlotCount, -1);
	int32 MasterCount = 0;

	FProlongation Prolong = BuildProlongation(SlotCount, RawRows, IsMaster, MasterIds, MasterCount);

	LogCouplingDiagnostics(CutSet, Res, SlotCount, MasterCount);

	TimeProlong = FClock::now();

	// Assemble the output operators.
	FAdaptiveGrid Out;
	Out.PMin = PMin;
	Out.Scale = Scale;
	Out.NumSlots = SlotCount;
	Out.NumMasters = MasterCount;
	Out.Prolong = std::move(Prolong);

	FillSlotPositions(Out, PMin, RootWidth, FineDepth, SlotCount, MasterCount, NodeCoords, MasterIds);

	FillLeafBoxes(Out, PMin, RootWidth, LeafCount, FineDepth, Leaves);

	FillVertexBinding(Out, VRest, PMin, RootWidth, VertCount, Leaves, VertLeaf);

	// Off-grid insulation, spring side: a vertex reading an insulated leaf drops its W row (the
	// consumers treat an empty row as no spring, not a zero-target one).
	if (!LeafInsulated.empty())
	{
		Out.VertLive.assign(VertCount, 1);
		for (int32 Vert = 0; Vert < VertCount; ++Vert)
		{
			if (LeafInsulated[VertLeaf[Vert]])
			{
				Out.VertLive[Vert] = 0;
			}
		}

		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			if (LeafInsulated[Leaf])
			{
				Out.InsulatedLeaves.push_back(Leaf);
			}
		}
	}

	AllocateElementOperators(Out, ElemCount, Scale);
	Out.SurfaceElemCount = SurfaceElemCount;

	for (int32 Elem = 0; Elem < ElemCount; ++Elem)
	{
		const FFieldSample& Sample = Samples[Elem];
		const int32 Tri = Sample.Tri;
		Out.ElemTri(Elem) = Tri;

		for (int32 k = 0; k < 3; ++k)
		{
			Out.ElemPos(Elem, k) = Sample.Pos(k);
		}

		const Vec3 P = ElemPoints[Elem];
		const FLeaf& Leaf = Leaves[ElemLeaf[Elem]];
		Vec3 LeafLo;
		Vec3 LeafHi;
		CellBox(PMin, RootWidth, Leaf.Depth, Leaf.I, LeafLo, LeafHi);
		const Vec3 Width = (LeafHi - LeafLo).cwiseMax(1e-30);

		Vec3 Frac;
		for (int32 k = 0; k < 3; ++k)
		{
			Frac(k) = std::min(1.0, std::max(0.0, (P(k) - LeafLo(k)) / Width(k)));
		}

		Out.ElemFrac.row(Elem) = Frac.transpose();
		Out.ElemBary.row(Elem) = Sample.Bary.transpose();

		Mat38 G;
		GmatUnit(Frac(0), Frac(1), Frac(2), G);

		for (int32 Row = 0; Row < 3; ++Row)
		{
			// Global-logical (a uniform tree matches BuildCache).
			G.row(Row) /= (Width(Row) * Scale);
		}

		Out.GMat[Elem] = G;

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Out.CornerIdx(Elem, Corner) = Leaf.Corner[Corner];
		}

		const Vec3 Edge0 = (VRest.row(F(Tri, 1)) - VRest.row(F(Tri, 0))).transpose();
		const Vec3 Edge1 = (VRest.row(F(Tri, 2)) - VRest.row(F(Tri, 0))).transpose();
		const Vec3 Normal = Edge0.cross(Edge1);
		const double NormalLen = Normal.norm();

		Out.Area(Elem) = (ElemCount == FaceCount) ? 0.5 * NormalLen : Sample.Area;
		Out.Nu.row(Elem) = (Normal / NormalLen).transpose();
	}

	if (!LeafInsulated.empty())
	{
		for (int32 Elem = 0; Elem < ElemCount; ++Elem)
		{
			if (LeafInsulated[ElemLeaf[Elem]])
			{
				Out.Area(Elem) = 0.0;
			}
		}
	}

	const FLipAudit Lips = AuditLipSeparation(Mesh, VRest, VertCount, VertLeaf, Out);

	LogQuadratureDiagnostics(Out, FaceCount, Settings.Lattice.FieldSamplesTotal, OverrideReadCount, OverrideNoTriCount,
		Lips, StrandedCount, VertCount, ElemCount, UnrescuedCount);

	const FClock::time_point TimeEnd = FClock::now();
	JOULE_LOG(Display, Adaptive, "Timing: weld %.1f ms | prolong %.1f | assemble %.1f | total %.1f (tree: shared lattice)",
		JOULE::MsBetween(TimeStart, TimeWeld), JOULE::MsBetween(TimeWeld, TimeProlong), JOULE::MsBetween(TimeProlong, TimeEnd),
		JOULE::MsBetween(TimeStart, TimeEnd));

	return Out;
}

#include "JOULECore/Internal/JOULE/Voxel/MapResidual.h"
