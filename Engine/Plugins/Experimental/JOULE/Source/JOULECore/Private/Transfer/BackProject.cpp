// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Transfer/BackProject.h"
#include "JOULECore/Internal/JOULE/Atlas/Pack.h"
#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Transfer/TriBVH.h"
#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULECore/Internal/JOULE/Voxel/CutCollar.h"
#include "JOULE/Core/JouleConfig.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

static constexpr int32 GMaxBlendSources = 6;
static constexpr double GBlendWeightFloor = 1e-12;
static constexpr double GTransferInf = 1e300;
static constexpr double GTransferPadFrac     = 0.03;
static constexpr double GTransferBinFracMin  = 0.7;
static constexpr double GTransferBinFracMax  = 1.6001;
static constexpr double GTransferBinFracStep = 0.05;
static constexpr double GTransferMinExtent = 1e-12;
static constexpr int32 GFloodStartBound = 2;
static constexpr int32 GFloodBoundStep  = 2;
static constexpr double GFloodTieCellFrac    = 0.25;
static constexpr int32  GFloodTieDepthMargin = 2;
static constexpr double GSliceSnapFrac = 0.01;
static constexpr int32 GChordSamplesPerCell = 4;
static constexpr int32 GChartViolationLogMax = 8;

static double SignedUvAreaOf(const TArray<int32>& Ind, const TArray<FVector2f>& UV, int32 Tri)
{
	const FVector2f& A = UV[Ind[3 * Tri]];
	const FVector2f& B = UV[Ind[3 * Tri + 1]];
	const FVector2f& C = UV[Ind[3 * Tri + 2]];
	return double(B.X - A.X) * double(C.Y - A.Y) - double(B.Y - A.Y) * double(C.X - A.X);
}

static bool OutMapInjective(const TArray<int32>& Ind, const TArray<FVector2f>& UV)
{
	int64 PosCount        = 0;
	int64 NegCount        = 0;
	int64 DegenerateCount = 0;

	const int32 TriCount = Ind.Num() / 3;
	for (int32 Tri = 0; Tri < TriCount; ++Tri)
	{
		const double Area = SignedUvAreaOf(Ind, UV, Tri);
		if (Area > 0.0)
		{
			++PosCount;
		}
		else if (Area < 0.0)
		{
			++NegCount;
		}
		else
		{
			++DegenerateCount;
		}
	}

	JOULE_LOG(Display, Validate, "Out map: %lld pos, %lld neg, %lld degenerate (of %d tris)",
		static_cast<int64>(PosCount), static_cast<int64>(NegCount), static_cast<int64>(DegenerateCount), TriCount);

	return PosCount == 0 || NegCount == 0;
}

static void PackTransferredCharts(JOULE::FJOULEResult& Out, const std::vector<int32>& FineChart, const std::vector<int32>& SourceChart)
{
	int32 NumCharts = 0;
	for (int32 Chart : FineChart)
	{
		NumCharts = std::max(NumCharts, Chart + 1);
	}

	for (int32 Chart : SourceChart)
	{
		NumCharts = std::max(NumCharts, Chart + 1);
	}

	if (NumCharts == 0 || Out.Transfer.VertexUVs.Num() != static_cast<int32>(FineChart.size())
		|| Out.Source.UVs.Num() != static_cast<int32>(SourceChart.size()))
	{
		return;
	}

	const double Big = std::numeric_limits<double>::max();
	std::vector<JOULE::Vec2> Mn(NumCharts, JOULE::Vec2(Big, Big));
	std::vector<JOULE::Vec2> Mx(NumCharts, JOULE::Vec2(-Big, -Big));
	std::vector<char> bHasFine(NumCharts, 0);

	for (int32 i = 0; i < Out.Transfer.VertexUVs.Num(); ++i)
	{
		const JOULE::Vec2 Uv(Out.Transfer.VertexUVs[i].X, Out.Transfer.VertexUVs[i].Y);
		Mn[FineChart[i]] = Mn[FineChart[i]].cwiseMin(Uv);
		Mx[FineChart[i]] = Mx[FineChart[i]].cwiseMax(Uv);
		bHasFine[FineChart[i]] = 1;
	}

	std::vector<JOULE::Vec2> SrcMn(NumCharts, JOULE::Vec2(Big, Big));
	std::vector<JOULE::Vec2> SrcMx(NumCharts, JOULE::Vec2(-Big, -Big));
	for (int32 i = 0; i < Out.Source.UVs.Num(); ++i)
	{
		const JOULE::Vec2 Uv(Out.Source.UVs[i].X, Out.Source.UVs[i].Y);
		SrcMn[SourceChart[i]] = SrcMn[SourceChart[i]].cwiseMin(Uv);
		SrcMx[SourceChart[i]] = SrcMx[SourceChart[i]].cwiseMax(Uv);
	}

	std::vector<double> CellW(NumCharts, 0.0);
	std::vector<double> CellH(NumCharts, 0.0);
	for (int32 Chart = 0; Chart < NumCharts; ++Chart)
	{
		if (!bHasFine[Chart])
		{
			Mn[Chart] = SrcMn[Chart];
			Mx[Chart] = SrcMx[Chart];
		}

		if (Mn[Chart].x() > Mx[Chart].x())
		{
			// Present in neither half (id gap): a zero cell, pinned at the origin by bSkipEmpty.
			Mn[Chart] = JOULE::Vec2(0, 0);
			Mx[Chart] = JOULE::Vec2(0, 0);
		}

		CellW[Chart] = Mx[Chart].x() - Mn[Chart].x();
		CellH[Chart] = Mx[Chart].y() - Mn[Chart].y();
	}

	double MaxDim = 0.0;
	for (int32 Chart = 0; Chart < NumCharts; ++Chart)
	{
		MaxDim = std::max({MaxDim, CellW[Chart], CellH[Chart]});
	}

	const double Pad = GTransferPadFrac * MaxDim;

	std::vector<int32> Order(NumCharts);
	for (int32 Chart = 0; Chart < NumCharts; ++Chart)
	{
		Order[Chart] = Chart;
	}

	std::sort(Order.begin(), Order.end(), [&CellH](int32 A, int32 B) { return CellH[A] > CellH[B]; });

	double TotalArea = 0.0;
	double MinW = 0.0;
	for (int32 Chart = 0; Chart < NumCharts; ++Chart)
	{
		if (CellW[Chart] > 0.0 || CellH[Chart] > 0.0)
		{
			TotalArea += (CellW[Chart] + Pad) * (CellH[Chart] + Pad);
			MinW = std::max(MinW, CellW[Chart] + Pad);
		}
	}

	std::vector<JOULE::Vec2> BestPlace;
	double BestArea = GTransferInf;
	for (double Frac = GTransferBinFracMin; Frac <= GTransferBinFracMax; Frac += GTransferBinFracStep)
	{
		const double BinW = std::max(std::sqrt(TotalArea) * Frac, MinW);
		std::vector<JOULE::Vec2> Place;
		const double H = JOULE::SkylinePack(CellW, CellH, Order, BinW, Pad, /*bSkipEmpty*/ true, Place);

		if (BinW * H < BestArea)
		{
			BestArea = BinW * H;
			BestPlace = MoveTemp(Place);
		}
	}

	if (BestPlace.empty())
	{
		BestPlace.assign(NumCharts, JOULE::Vec2(0, 0));
	}

	double MaxX = 0.0;
	double MaxY = 0.0;
	for (int32 i = 0; i < Out.Transfer.VertexUVs.Num(); ++i)
	{
		const int32 Chart = FineChart[i];
		Out.Transfer.VertexUVs[i].X = static_cast<float>(Out.Transfer.VertexUVs[i].X - Mn[Chart].x() + BestPlace[Chart].x());
		Out.Transfer.VertexUVs[i].Y = static_cast<float>(Out.Transfer.VertexUVs[i].Y - Mn[Chart].y() + BestPlace[Chart].y());
		MaxX = std::max(MaxX, static_cast<double>(Out.Transfer.VertexUVs[i].X));
		MaxY = std::max(MaxY, static_cast<double>(Out.Transfer.VertexUVs[i].Y));
	}

	const double Scale = 1.0 / std::max({MaxX, MaxY, GTransferMinExtent});

	Out.Transfer.ChartPackTransforms.SetNumUninitialized(NumCharts);
	for (int32 Chart = 0; Chart < NumCharts; ++Chart)
	{
		Out.Transfer.ChartPackTransforms[Chart] = FVector3f(static_cast<float>(Scale),
			static_cast<float>((BestPlace[Chart].x() - Mn[Chart].x()) * Scale),
			static_cast<float>((BestPlace[Chart].y() - Mn[Chart].y()) * Scale));
	}

	for (FVector2f& Uv : Out.Transfer.VertexUVs)
	{
		Uv.X = static_cast<float>(Uv.X * Scale);
		Uv.Y = static_cast<float>(Uv.Y * Scale);
	}

	for (int32 i = 0; i < Out.Source.UVs.Num(); ++i)
	{
		const int32 Chart = SourceChart[i];
		Out.Source.UVs[i].X = static_cast<float>((Out.Source.UVs[i].X - Mn[Chart].x() + BestPlace[Chart].x()) * Scale);
		Out.Source.UVs[i].Y = static_cast<float>((Out.Source.UVs[i].Y - Mn[Chart].y() + BestPlace[Chart].y()) * Scale);
	}

	JOULE_LOG(Display, Transfer, "Fine-driven pack: %d charts -> unit square (content %.3g x %.3g pre-fit)",
		NumCharts, MaxX, MaxY);
}

static int32 ClampGridCell(int32 Cell, int32 Res)
{
	return std::max(0, std::min(Res - 1, Cell));
}

struct FLatticeFrame
{
	int64 Flat(const int32 Cell[3]) const
	{
		return (static_cast<int64>(Cell[0]) * FineRes + Cell[1]) * FineRes + Cell[2];
	}

	void Unflat(int64 Flat, int32 OutCell[3]) const
	{
		OutCell[2] = static_cast<int32>(Flat % FineRes);
		OutCell[1] = static_cast<int32>((Flat / FineRes) % FineRes);
		OutCell[0] = static_cast<int32>(Flat / (static_cast<int64>(FineRes) * FineRes));
	}

	void VoxelOf(const JOULE::Vec3& P, int32 OutCell[3]) const
	{
		const JOULE::Vec3 Q = (P - PMin) * Scale;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			OutCell[Axis] = ClampGridCell(static_cast<int32>(std::floor(Q(Axis))), FineRes);
		}
	}

	JOULE::Vec3 CellMin(int32 i, int32 j, int32 k) const
	{
		return JOULE::Vec3(PMin(0) + i / Scale, PMin(1) + j / Scale, PMin(2) + k / Scale);
	}

	JOULE::Vec3 CellMax(int32 i, int32 j, int32 k) const
	{
		return JOULE::Vec3(PMin(0) + (i + 1) / Scale, PMin(1) + (j + 1) / Scale, PMin(2) + (k + 1) / Scale);
	}
	
	/** World min corner of the lattice root box */
	JOULE::Vec3 PMin = JOULE::Vec3::Zero();

	/** Fine cells per world unit */
	double Scale = 0.0;

	/** Fine cells per axis, and the octree depth that resolution corresponds to */
	int32 FineRes   = 0;
	int32 FineDepth = 0;

	/** World width of one fine cell */
	double CellW = 0.0;
};

static FLatticeFrame ResolveFrame(const JOULE::FBuildContext& Ctx, JOULE::FMesh& Final, int32 MaxCutDepth)
{
	JOULE::Vec3   PMin;
	double BaseScale = 0.0;
	int32  BaseRes   = 0;

	if (Final.Field.Lattice && Final.Field.Lattice->Scale > 0.0)
	{
		PMin = Final.Field.Lattice->PMin;
		BaseScale = Final.Field.Lattice->Scale;
		BaseRes = Final.Field.Lattice->Res;
	}
	else if (Final.Field.bGridFrozen && Final.Field.GridScale > 0.0)
	{
		PMin = Final.Field.GridPMin;
		BaseScale = Final.Field.GridScale;
		BaseRes = Final.Field.Res;
	}
	else
	{
		PMin = JOULE::GridPMin(Final);
		BaseScale = JOULE::GridScale(Final);
		BaseRes = JOULE::GridRes(Final);
	}

	if (BaseRes <= 0)
	{
		BaseRes = Ctx.Config.Run.Res;
	}

	FLatticeFrame Frame;
	Frame.FineDepth = std::max(JOULE::DepthOfRes(BaseRes), MaxCutDepth);
	Frame.FineRes = 1 << Frame.FineDepth;
	Frame.PMin = PMin;
	Frame.Scale = BaseScale * (static_cast<double>(Frame.FineRes) / static_cast<double>(BaseRes));
	Frame.CellW = 1.0 / Frame.Scale;

	if ((1 << JOULE::DepthOfRes(BaseRes)) != BaseRes)
	{
		JOULE_LOG(Display, Transfer, "WARNING: base res %d is not a power of two; fine lattice may misalign", BaseRes);
	}

	return Frame;
}

static JOULE::FCutSet UnionCutsOf(const JOULE::FMesh& Final, const JOULE::FCutPipelineResult& Res)
{
	JOULE::FCutSet Union = Final.Field.Cuts;

	for (const JOULE::FHoistIsland& Island : Res.Islands)
	{
		for (const JOULE::FCutFace& Face : Island.Mesh.Field.Cuts.All())
		{
			Union.Add(Face);
		}
	}

	for (const JOULE::FMesh& Chart : Res.ChartMeshes)
	{
		for (const JOULE::FCutFace& Face : Chart.Field.Cuts.All())
		{
			Union.Add(Face);
		}
	}

	return Union;
}

static void AddUnionCollars(const JOULE::FMesh& Final, const JOULE::FCutPipelineResult& Res, JOULE::FCutSet& Cuts)
{
	for (const JOULE::FCutFace& Face : JOULE::GrownCollarFaces(Final))
	{
		Cuts.Add(Face);
	}

	for (const JOULE::FHoistIsland& Island : Res.Islands)
	{
		for (const JOULE::FCutFace& Face : JOULE::GrownCollarFaces(Island.Mesh))
		{
			Cuts.Add(Face);
		}
	}

	for (const JOULE::FMesh& Chart : Res.ChartMeshes)
	{
		for (const JOULE::FCutFace& Face : JOULE::GrownCollarFaces(Chart))
		{
			Cuts.Add(Face);
		}
	}
}

struct FUnionCoupling
{
	JOULE::FCutSet RecordCuts;
	JOULE::FCutSet CouplingCuts;
	FLatticeFrame Frame;
	std::unordered_set<int64> TearFaces;
};

static FUnionCoupling BuildUnionCoupling(const JOULE::FBuildContext& Ctx, JOULE::FMesh& Final,
                                         const JOULE::FCutPipelineResult& Res)
{
	FUnionCoupling Out;
	Out.RecordCuts = UnionCutsOf(Final, Res);
	Out.CouplingCuts = Out.RecordCuts;
	AddUnionCollars(Final, Res, Out.CouplingCuts);
	Out.Frame = ResolveFrame(Ctx, Final, Out.CouplingCuts.MaxDepth());

	for (const JOULE::FUniformFace& Face : Out.RecordCuts.ToUniformSet(Out.Frame.FineRes))
	{
		Out.TearFaces.insert(Face.Cell * 3 + Face.Axis);
	}

	return Out;
}

static void BuildCutFaceTris(const JOULE::FCutSet& Cuts, const FLatticeFrame& Frame, JOULE::MatX& OutPts, JOULE::MatXi& OutTris)
{
	const std::vector<JOULE::FCutFace>& CutFaces = Cuts.All();
	const int32 Num = static_cast<int32>(CutFaces.size());

	OutPts.resize(4 * Num, 3);
	OutTris.resize(2 * Num, 3);

	const double RootW = Frame.FineRes / Frame.Scale;
	for (int32 Face = 0; Face < Num; ++Face)
	{
		const JOULE::FCutFace& Cut = CutFaces[Face];
		const double W = RootW / static_cast<double>(1 << Cut.Depth);
		const int32 Axis = Cut.Axis;
		const int32 O1 = (Axis + 1) % 3;
		const int32 O2 = (Axis + 2) % 3;
		JOULE::Vec3 Base;
		Base(Axis) = Frame.PMin(Axis) + Cut.I[Axis] * W;
		Base(O1) = Frame.PMin(O1) + Cut.I[O1] * W;
		Base(O2) = Frame.PMin(O2) + Cut.I[O2] * W;

		JOULE::Vec3 E1 = JOULE::Vec3::Zero();
		JOULE::Vec3 E2 = JOULE::Vec3::Zero();
		E1(O1) = W;
		E2(O2) = W;

		OutPts.row(4 * Face) = Base.transpose();
		OutPts.row(4 * Face + 1) = (Base + E1).transpose();
		OutPts.row(4 * Face + 2) = (Base + E1 + E2).transpose();
		OutPts.row(4 * Face + 3) = (Base + E2).transpose();
		OutTris.row(2 * Face) << 4 * Face, 4 * Face + 1, 4 * Face + 2;
		OutTris.row(2 * Face + 1) << 4 * Face, 4 * Face + 2, 4 * Face + 3;
	}
}

struct FWeldKey
{
	/** The quantized rest position */
	int64 Px;
	int64 Py;
	int64 Pz;

	/** The coupling-canonical cell of the emitting fragment */
	int64 Cell;

	/** Exact match on all four fields */
	bool operator==(const FWeldKey& Other) const
	{
		return Px == Other.Px && Py == Other.Py && Pz == Other.Pz && Cell == Other.Cell;
	}
};

struct FWeldHash
{
	/** FNV-1a over the key's four fields */
	size_t operator()(const FWeldKey& Key) const
	{
		size_t Hash = 1469598103934665603ull;
		for (int64 Value : {Key.Px, Key.Py, Key.Pz, Key.Cell})
		{
			Hash = (Hash ^ static_cast<size_t>(Value)) * 1099511628211ull;
		}

		return Hash;
	}
};

struct FCutPlane
{
	int32 Axis  = 0;
	int32 Plane = 0;

	bool operator<(const FCutPlane& Other) const
	{
		return Axis != Other.Axis ? Axis < Other.Axis : Plane < Other.Plane;
	}
};

struct FSideCorrectTransfer
{
	/** The original fine mesh the UVs are transferred back onto */
	const JOULE::FJOULEMesh& Orig;

	/** The sample target: rest geometry + solved UVs (the packed atlas, or the final single chart) */
	const JOULE::FMesh& Target;

	/** Per-target-vertex chart id (atlas); null = single chart 0 */
	const JOULE::VecXi* ChartOfVert = nullptr;

	/** The shared lattice frame, at the coupling depth */
	const FLatticeFrame& Frame;

	/** The coupling cut set: the record plus the collar */
	const JOULE::FCutSet& Cuts;

	/** The TEAR set (the RECORDED cut faces as uniform fine keys, Flat(loCell) * 3 + Axis): the
	 *  exact voxel faces the solve decoupled, hence the exact faces the coarse tear was realized
	 *  across, and the ONLY faces the weld opens across. Cuts -- record plus collar -- drives the
	 *  gate and the sampling floods; tearing on the collar too opens zero-jump phantom seams
	 *  wherever it crosses the surface. */
	const std::unordered_set<int64>& TearFaces;

	/** The cut set as uniform fine faces: Flat(loCell) * 3 + Axis. Exact relabelling (FineDepth >= every recorded depth). */
	std::unordered_set<int64> CutFaces;

	/** Target tris per fine cell, by TRUE overlap (clip test), so a lip never registers across its own cut */
	std::unordered_map<int64, std::vector<int32>> CellTris;

	/** Chart per fine cell, from the coarse geometry registered there. -2 = MIXED (a cell holding more
	 *  than one chart's coarse tris -- a membrane defect in its own right, counted separately). */
	std::unordered_map<int64, int32> CellChart;

	/** Validation tallies: emitted tris whose corners span charts, and cells holding more than one chart */
	int64 ChartViolations = 0;
	int64 MixedCellCount  = 0;

	/** BVH over the target's rest triangles: the unrestricted closest-point query */
	JOULE::FTriBVH TriBvh;

	/** Decoupled faces as world rectangles + their BVH: the seam-safety distance gate */
	JOULE::MatX CutPts;
	JOULE::MatXi CutTris;
	JOULE::FTriBVH CutBvh;

	/**
	 * The WORKING fine mesh: the original, conformally sliced along the cut-hosting planes. Per
	 * working vertex: position + attribute provenance in the original-vertex basis (kept exact through
	 * every split).
	 */
	std::vector<JOULE::Vec3> WorkPos;
	std::vector<JOULE::FVertexSource> WorkSrc;
	std::vector<int32> WorkIdx;

	/** The emitted mesh: welded positions, sampled UVs and charts, provenance, and connectivity */
	std::vector<FVector3d> OutPos;
	std::vector<FVector2f> OutUv;
	std::vector<int32> OutChart;
	std::vector<JOULE::FVertexSource> OutSrc;
	std::vector<int32> OutIdx;
	std::vector<int32> OutTriChart;

	/** Per OUTPUT vertex: the emitting face's cell -- side-exact and surface-adjacent -- that the
	 *  local sampling floods from (the weld keys on FRepCell::Canonical instead). */
	std::vector<int64> OutCtx;

	/** Weld key -> output vertex id */
	std::unordered_map<FWeldKey, int32, FWeldHash> Weld;

	/** Sampling tallies: gated global hits, local floods, and floods that reached nothing */
	int64 GateAccepted   = 0;
	int64 ContextSampled = 0;
	int64 SampleMisses   = 0;

	bool FaceCutBetween(const int32 LoCell[3], int32 Axis) const
	{
		return CutFaces.count(Frame.Flat(LoCell) * 3 + Axis) > 0;
	}

	bool TearBetween(const int32 LoCell[3], int32 Axis) const
	{
		return TearFaces.count(Frame.Flat(LoCell) * 3 + Axis) > 0;
	}

	int32 ChartOf(int32 Tri) const
	{
		return ChartOfVert ? (*ChartOfVert)(Target.F(Tri, 0)) : 0;
	}

	void BuildCellCharts()
	{
		for (const auto& [CellFlat, TrisInCell] : CellTris)
		{
			int32 Chart = ChartOf(TrisInCell[0]);
			for (int32 Tri : TrisInCell)
			{
				if (ChartOf(Tri) != Chart)
				{
					Chart = -2;
					++MixedCellCount;
					break;
				}
			}

			CellChart.emplace(CellFlat, Chart);
		}
	}

	int32 ChartOfCell(const int32 Cell[3]) const
	{
		const auto Found = CellChart.find(Frame.Flat(Cell));
		return Found != CellChart.end() ? Found->second : -1;
	}

	bool ValidateTriCharts(const int32 Context[3][3]) const
	{
		int32 Chart = -1;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 CornerChart = ChartOfCell(Context[Corner]);
			if (CornerChart < 0)
			{
				continue;
			}

			if (Chart < 0)
			{
				Chart = CornerChart;
			}
			else if (Chart != CornerChart)
			{
				return false;
			}
		}

		return true;
	}

	JOULE::Vec2 UvOfBary(int32 Tri, const JOULE::Vec3& Bary) const
	{
		return Bary(0) * Target.V.row(Target.F(Tri, 0)).transpose()
		     + Bary(1) * Target.V.row(Target.F(Tri, 1)).transpose()
		     + Bary(2) * Target.V.row(Target.F(Tri, 2)).transpose();
	}

	static int32 Cheb(const int32 A[3], const int32 B[3])
	{
		int32 Dist = 0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Dist = std::max(Dist, FMath::Abs(A[Axis] - B[Axis]));
		}

		return Dist;
	}

	void BuildOccupancy()
	{
		const int32 FaceCount = Target.NumFaces();
		std::vector<std::vector<int64>> TriCells(FaceCount);

		ParallelFor(FaceCount, [this, &TriCells](int32 Tri)
		{
			const JOULE::Vec3 A = Target.VRest.row(Target.F(Tri, 0)).transpose();
			const JOULE::Vec3 B = Target.VRest.row(Target.F(Tri, 1)).transpose();
			const JOULE::Vec3 C = Target.VRest.row(Target.F(Tri, 2)).transpose();

			const double TriArea = 0.5 * (B - A).cross(C - A).norm();
			int32 CellA[3];
			int32 CellB[3];
			int32 CellC[3];
			Frame.VoxelOf(A, CellA);
			Frame.VoxelOf(B, CellB);
			Frame.VoxelOf(C, CellC);

			std::vector<JOULE::Vec3> Poly;
			for (int32 i = std::min({CellA[0], CellB[0], CellC[0]}); i <= std::max({CellA[0], CellB[0], CellC[0]}); ++i)
			{
				for (int32 j = std::min({CellA[1], CellB[1], CellC[1]}); j <= std::max({CellA[1], CellB[1], CellC[1]}); ++j)
				{
					for (int32 k = std::min({CellA[2], CellB[2], CellC[2]}); k <= std::max({CellA[2], CellB[2], CellC[2]}); ++k)
					{
						Poly.clear();
						JOULE::Geometry::ClipTriangleToVoxel(A, B, C, Frame.CellMin(i, j, k), Frame.CellMax(i, j, k), Poly);
						if (Poly.size() < 3)
						{
							continue;
						}

						double Area = 0.0;
						for (size_t Fan = 2; Fan < Poly.size(); ++Fan)
						{
							Area += 0.5 * (Poly[Fan - 1] - Poly[0]).cross(Poly[Fan] - Poly[0]).norm();
						}

						if (Area <= 1e-9 * TriArea)
						{
							continue;
						}

						const int32 Cell[3] = {i, j, k};
						TriCells[Tri].push_back(Frame.Flat(Cell));
					}
				}
			}
		});

		for (int32 Tri = 0; Tri < FaceCount; ++Tri)
		{
			for (int64 Cell : TriCells[Tri])
			{
				CellTris[Cell].push_back(Tri);
			}
		}
	}

	struct FLocalHit
	{
		double DistSq = std::numeric_limits<double>::max();
		JOULE::Vec2   Uv     = JOULE::Vec2(0, 0);
		int32  Tri    = -1;
		int32  Depth  = std::numeric_limits<int32>::max();
	};

	struct FFloodCell
	{
		int64 Cell  = 0;
		int32 Depth = 0;
	};

	FLocalHit ProjectLocal(const JOULE::Vec3& P, const int32 Start[3]) const
	{
		constexpr int32 Cap = 16;
		const double TieDist = GFloodTieCellFrac * Frame.CellW;
		FLocalHit Best;
		int32 Bound = GFloodStartBound;
		std::unordered_set<int64> Seen;
		std::unordered_set<int32> Scanned;
		std::vector<FFloodCell> Queue;
		std::vector<FFloodCell> Deferred;

		Seen.insert(Frame.Flat(Start));
		Queue.push_back({Frame.Flat(Start), 0});

		for (;;)
		{
			for (size_t Head = 0; Head < Queue.size(); ++Head)
			{
				int32 Cell[3];
				Frame.Unflat(Queue[Head].Cell, Cell);
				const int32 Depth = Queue[Head].Depth;

				const auto Found = CellTris.find(Queue[Head].Cell);
				if (Found != CellTris.end())
				{
					for (int32 Tri : Found->second)
					{
						if (!Scanned.insert(Tri).second)
						{
							continue;
						}

						const JOULE::Vec3 A = Target.VRest.row(Target.F(Tri, 0)).transpose();
						const JOULE::Vec3 B = Target.VRest.row(Target.F(Tri, 1)).transpose();
						const JOULE::Vec3 C = Target.VRest.row(Target.F(Tri, 2)).transpose();
						JOULE::Vec3 Foot;
						JOULE::Vec3 Bary;
						JOULE::ClosestOnTriangle(P, A, B, C, Foot, Bary);

						const double Dist = (P - Foot).norm();
						const double BestDist = Best.Tri >= 0 ? std::sqrt(Best.DistSq) : std::numeric_limits<double>::max();
						if (Dist < BestDist - TieDist
							|| (Dist < BestDist + TieDist && Depth + GFloodTieDepthMargin < Best.Depth))
						{
							Best.DistSq = Dist * Dist;
							Best.Uv = UvOfBary(Tri, Bary);
							Best.Tri = Tri;
							Best.Depth = Depth;
						}
					}
				}

				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					for (int32 Dir = -1; Dir <= 1; Dir += 2)
					{
						int32 Next[3] = {Cell[0], Cell[1], Cell[2]};
						Next[Axis] += Dir;
						if (Next[Axis] < 0 || Next[Axis] >= Frame.FineRes)
						{
							continue;
						}

						if (FaceCutBetween(Dir > 0 ? Cell : Next, Axis))
						{
							continue;
						}

						const int64 NextFlat = Frame.Flat(Next);
						if (!Seen.insert(NextFlat).second)
						{
							continue;
						}

						if (Cheb(Next, Start) > Bound)
						{
							Deferred.push_back({NextFlat, Depth + 1});
						}
						else
						{
							Queue.push_back({NextFlat, Depth + 1});
						}
					}
				}
			}

			Queue.clear();

			if (Best.Tri >= 0)
			{
				const int32 Need = std::min(Cap,
					static_cast<int32>(std::ceil(std::sqrt(Best.DistSq) * Frame.Scale)) + 1);
				if (Need <= Bound)
				{
					break;
				}

				Bound = Need;
			}
			else
			{
				if (Bound >= Cap)
				{
					break;
				}

				Bound = std::min(Cap, Bound + GFloodBoundStep);
			}

			size_t Kept = 0;
			for (const FFloodCell& Entry : Deferred)
			{
				int32 Cell[3];
				Frame.Unflat(Entry.Cell, Cell);
				if (Cheb(Cell, Start) <= Bound)
				{
					Queue.push_back(Entry);
				}
				else
				{
					Deferred[Kept++] = Entry;
				}
			}

			Deferred.resize(Kept);

			if (Queue.empty())
			{
				break;
			}
		}

		return Best;
	}

	struct FRepCell
	{
		/** The weld-canonical cell: the component minimum */
		int64 Canonical = 0;

		/** The emitting face's own cell, which the sampling floods from */
		int64 Emitting  = 0;
	};

	FRepCell RepCellOf(const JOULE::Vec3& PQ, const JOULE::Vec3& FaceCentroid) const
	{
		// Covers the slice's 1%-of-a-cell vertex snap: a snapped seam vertex sits up to that far off
		// its plane and must still see both incident cells to tear.
		constexpr double FaceEps = 1.5e-2;

		int32 Cand[3][2];
		int32 CandNum[3];
		int32 Emit[3];

		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Q = (PQ(Axis) - Frame.PMin(Axis)) * Frame.Scale;
			const double Floor = std::floor(Q);
			const double Frac = Q - Floor;
			const int32 Base = ClampGridCell(static_cast<int32>(Floor), Frame.FineRes);
			Cand[Axis][0] = Base;
			CandNum[Axis] = 1;
			if (Frac < FaceEps && Base - 1 >= 0)
			{
				Cand[Axis][CandNum[Axis]++] = Base - 1;
			}
			else if (Frac > 1.0 - FaceEps && Base + 1 < Frame.FineRes)
			{
				Cand[Axis][CandNum[Axis]++] = Base + 1;
			}

			Emit[Axis] = Cand[Axis][0];
			if (CandNum[Axis] == 2)
			{
				// A coplanar face's centroid lands exactly ON the plane; >= sends it +side, the same
				// determinism the coplanar-strip convention downstream relies on.
				const int32 Hi = std::max(Cand[Axis][0], Cand[Axis][1]);
				const int32 Lo = std::min(Cand[Axis][0], Cand[Axis][1]);
				const double CentroidQ = (FaceCentroid(Axis) - Frame.PMin(Axis)) * Frame.Scale;
				Emit[Axis] = CentroidQ >= static_cast<double>(Hi) ? Hi : Lo;
			}
		}

		int32 Cells[8][3];
		int32 NumCells = 0;
		int32 EmitIdx = 0;

		for (int32 i = 0; i < CandNum[0]; ++i)
		{
			for (int32 j = 0; j < CandNum[1]; ++j)
			{
				for (int32 k = 0; k < CandNum[2]; ++k)
				{
					Cells[NumCells][0] = Cand[0][i];
					Cells[NumCells][1] = Cand[1][j];
					Cells[NumCells][2] = Cand[2][k];
					if (Cand[0][i] == Emit[0] && Cand[1][j] == Emit[1] && Cand[2][k] == Emit[2])
					{
						EmitIdx = NumCells;
					}

					++NumCells;
				}
			}
		}

		int32 Parent[8];
		for (int32 Ca = 0; Ca < NumCells; ++Ca)
		{
			Parent[Ca] = Ca;
		}

		auto Root = [&Parent](int32 Node)
		{
			while (Parent[Node] != Node)
			{
				Node = Parent[Node];
			}

			return Node;
		};

		for (int32 Ca = 0; Ca < NumCells; ++Ca)
		{
			for (int32 Cb = Ca + 1; Cb < NumCells; ++Cb)
			{
				int32 DiffAxis = -1;
				int32 DiffCount = 0;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					if (Cells[Ca][Axis] != Cells[Cb][Axis])
					{
						DiffAxis = Axis;
						++DiffCount;
					}
				}

				if (DiffCount == 1 && FMath::Abs(Cells[Ca][DiffAxis] - Cells[Cb][DiffAxis]) == 1)
				{
					const int32* LoCell = Cells[Ca][DiffAxis] < Cells[Cb][DiffAxis] ? Cells[Ca] : Cells[Cb];
					if (!TearBetween(LoCell, DiffAxis))
					{
						Parent[Root(Ca)] = Root(Cb);
					}
				}
			}
		}

		const int32 EmitRoot = Root(EmitIdx);
		int64 Canonical = std::numeric_limits<int64>::max();
		for (int32 Ca = 0; Ca < NumCells; ++Ca)
		{
			if (Root(Ca) == EmitRoot)
			{
				Canonical = std::min(Canonical, Frame.Flat(Cells[Ca]));
			}
		}

		return FRepCell{Canonical, Frame.Flat(Cells[EmitIdx])};
	}

	static JOULE::FVertexSource BlendSource(const JOULE::FVertexSource& S1, const JOULE::FVertexSource& S2, double T)
	{
		int32 Ids[GMaxBlendSources];
		double W[GMaxBlendSources];
		int32 Num = 0;

		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			const JOULE::FVertexSource& S = Pass ? S2 : S1;
			const double Scale = Pass ? T : 1.0 - T;
			for (int32 k = 0; k < 3; ++k)
			{
				if (S.Vertices[k] < 0 || S.Weights[k] == 0.0f)
				{
					continue;
				}

				bool bFound = false;
				for (int32 i = 0; i < Num && !bFound; ++i)
				{
					if (Ids[i] == S.Vertices[k])
					{
						W[i] += Scale * S.Weights[k];
						bFound = true;
					}
				}

				if (!bFound && Num < GMaxBlendSources)
				{
					Ids[Num] = S.Vertices[k];
					W[Num] = Scale * S.Weights[k];
					++Num;
				}
			}
		}

		JOULE::FVertexSource Blended;
		double Total = 0.0;
		int32 NumUsed = 0;

		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			int32 Best = -1;
			for (int32 i = 0; i < Num; ++i)
			{
				if (W[i] >= 0.0 && (Best < 0 || W[i] > W[Best]))
				{
					Best = i;
				}
			}

			if (Best < 0)
			{
				break;
			}

			Blended.Vertices[Slot] = Ids[Best];
			Blended.Weights[Slot] = static_cast<float>(W[Best]);
			Total += W[Best];
			W[Best] = -1.0;
			++NumUsed;
		}

		for (int32 Slot = 0; Slot < NumUsed; ++Slot)
		{
			Blended.Weights[Slot] = static_cast<float>(Blended.Weights[Slot] / std::max(Total, GBlendWeightFloor));
		}

		return Blended;
	}

	void SliceAlongCutPlanes()
	{
		// Cut-hosting plane -> the plane's tear cells as lateral O1 * FineRes + O2 keys
		std::map<FCutPlane, std::unordered_set<int64>> Planes;
		for (int64 FaceKey : TearFaces)
		{
			const int32 Axis = static_cast<int32>(FaceKey % 3);
			int32 LoCell[3];
			Frame.Unflat(FaceKey / 3, LoCell);
			const int32 O1 = (Axis + 1) % 3;
			const int32 O2 = (Axis + 2) % 3;

			Planes[{Axis, LoCell[Axis] + 1}].insert(static_cast<int64>(LoCell[O1]) * Frame.FineRes + LoCell[O2]);
		}

		for (const auto& [PlaneKey, TearCells] : Planes)
		{
			const int32 Axis = PlaneKey.Axis;
			const double X = Frame.PMin(Axis) + PlaneKey.Plane / Frame.Scale;
			const int32 O1 = (Axis + 1) % 3;
			const int32 O2 = (Axis + 2) % 3;

			const double Eps = GSliceSnapFrac * Frame.CellW;

			const int32 FaceCount = static_cast<int32>(WorkIdx.size()) / 3;

			const auto ClassifyFace = [&](int32 Face, int32 (&V)[3], double (&D)[3], int32 (&S)[3]) -> bool
			{
				V[0] = WorkIdx[3 * Face];
				V[1] = WorkIdx[3 * Face + 1];
				V[2] = WorkIdx[3 * Face + 2];

				bool bPos = false;
				bool bNeg = false;
				for (int32 k = 0; k < 3; ++k)
				{
					D[k] = WorkPos[V[k]](Axis) - X;
					S[k] = FMath::Abs(D[k]) <= Eps ? 0 : (D[k] > 0.0 ? 1 : -1);
					bPos = bPos || S[k] > 0;
					bNeg = bNeg || S[k] < 0;
				}

				return bPos && bNeg;
			};

			std::unordered_set<uint64> QualifiedEdges;
			for (int32 Face = 0; Face < FaceCount; ++Face)
			{
				int32 V[3];
				double D[3];
				int32 S[3];
				if (!ClassifyFace(Face, V, D, S))
				{
					continue;
				}

				double ChordU[2];
				double ChordW[2];
				uint64 ChordEdge[2];
				int32 NumChord = 0;
				for (int32 k = 0; k < 3 && NumChord < 2; ++k)
				{
					const int32 Kn = (k + 1) % 3;
					if (S[k] == 0)
					{
						ChordU[NumChord] = (WorkPos[V[k]](O1) - Frame.PMin(O1)) * Frame.Scale;
						ChordW[NumChord] = (WorkPos[V[k]](O2) - Frame.PMin(O2)) * Frame.Scale;
						ChordEdge[NumChord++] = 0;
					}
					else if (S[k] * S[Kn] < 0)
					{
						const double T = D[k] / (D[k] - D[Kn]);
						const JOULE::Vec3 P = WorkPos[V[k]] + T * (WorkPos[V[Kn]] - WorkPos[V[k]]);
						ChordU[NumChord] = (P(O1) - Frame.PMin(O1)) * Frame.Scale;
						ChordW[NumChord] = (P(O2) - Frame.PMin(O2)) * Frame.Scale;
						ChordEdge[NumChord++] = JOULE::PackUndirectedEdge(V[k], V[Kn]);
					}
				}

				if (NumChord < 2)
				{
					continue;
				}

				const int32 Steps = GChordSamplesPerCell * (1 + static_cast<int32>(std::ceil(std::max(
					std::abs(ChordU[1] - ChordU[0]), std::abs(ChordW[1] - ChordW[0])))));

				bool bHit = false;
				for (int32 Step = 0; Step <= Steps && !bHit; ++Step)
				{
					const double T = static_cast<double>(Step) / Steps; //-V609 
					const int64 CellU = ClampGridCell(static_cast<int32>(std::floor(ChordU[0] + T * (ChordU[1] - ChordU[0]))), Frame.FineRes);
					const int64 CellW2 = ClampGridCell(static_cast<int32>(std::floor(ChordW[0] + T * (ChordW[1] - ChordW[0]))), Frame.FineRes);
					bHit = TearCells.count(CellU * Frame.FineRes + CellW2) > 0;
				}

				if (bHit)
				{
					for (int32 Chord = 0; Chord < 2; ++Chord)
					{
						if (ChordEdge[Chord] != 0)
						{
							QualifiedEdges.insert(ChordEdge[Chord]);
						}
					}
				}
			}

			if (QualifiedEdges.empty())
			{
				continue;
			}

			std::unordered_map<uint64, int32> EdgeSplit;
			for (int32 Face = 0; Face < FaceCount; ++Face)
			{
				int32 V[3];
				double D[3];
				int32 S[3];
				if (!ClassifyFace(Face, V, D, S))
				{
					continue;
				}

				int32 CrossEdges = 0;
				int32 QualCount = 0;
				int32 QualK = -1;
				for (int32 k = 0; k < 3; ++k)
				{
					const int32 Kn = (k + 1) % 3;
					if (S[k] * S[Kn] < 0)
					{
						++CrossEdges;
						if (QualifiedEdges.count(JOULE::PackUndirectedEdge(V[k], V[Kn])) > 0)
						{
							++QualCount;
							QualK = k;
						}
					}
				}

				if (QualCount == 0)
				{
					continue;
				}

				const auto SplitEdge = [this, &EdgeSplit, Axis, X](int32 VA, int32 VB)
				{
					const int32 VLo = std::min(VA, VB);
					const int32 VHi = std::max(VA, VB);
					const uint64 EKey = JOULE::PackUndirectedEdge(VLo, VHi);
					const auto Found = EdgeSplit.find(EKey);
					if (Found != EdgeSplit.end())
					{
						return Found->second;
					}

					// Parameterized lo-id -> hi-id, so both incident faces derive the identical point.
					const double DLo = WorkPos[VLo](Axis) - X;
					const double DHi = WorkPos[VHi](Axis) - X;
					const double T = DLo / (DLo - DHi);
					const int32 Mid = static_cast<int32>(WorkPos.size());
					WorkPos.push_back(WorkPos[VLo] + T * (WorkPos[VHi] - WorkPos[VLo]));
					WorkSrc.push_back(BlendSource(WorkSrc[VLo], WorkSrc[VHi], T));
					EdgeSplit.emplace(EKey, Mid);
					return Mid;
				};

				if (QualCount < CrossEdges)
				{
					// Conformity fan: the neighbour split this edge, this face's chord missed the tear
					// cells. The shared point lies outside them, so no tear can need to open here.
					const int32 Kn = (QualK + 1) % 3;
					const int32 Ko = (QualK + 2) % 3;
					const int32 Mid = SplitEdge(V[QualK], V[Kn]);
					WorkIdx[3 * Face] = V[QualK];
					WorkIdx[3 * Face + 1] = Mid;
					WorkIdx[3 * Face + 2] = V[Ko];
					WorkIdx.push_back(Mid);
					WorkIdx.push_back(V[Kn]);
					WorkIdx.push_back(V[Ko]);
					continue;
				}

				int32 Poly[2][4];
				int32 Num[2] = {0, 0};
				for (int32 k = 0; k < 3; ++k)
				{
					const int32 Kn = (k + 1) % 3;
					if (S[k] >= 0)
					{
						Poly[0][Num[0]++] = V[k];
					}

					if (S[k] <= 0)
					{
						Poly[1][Num[1]++] = V[k];
					}

					if (S[k] * S[Kn] < 0)
					{
						const int32 Mid = SplitEdge(V[k], V[Kn]);
						Poly[0][Num[0]++] = Mid;
						Poly[1][Num[1]++] = Mid;
					}
				}

				bool bReuseSlot = true;
				for (int32 Side = 0; Side < 2; ++Side)
				{
					for (int32 Fan = 2; Fan < Num[Side]; ++Fan)
					{
						if (bReuseSlot)
						{
							WorkIdx[3 * Face] = Poly[Side][0];
							WorkIdx[3 * Face + 1] = Poly[Side][Fan - 1];
							WorkIdx[3 * Face + 2] = Poly[Side][Fan];
							bReuseSlot = false;
						}
						else
						{
							WorkIdx.push_back(Poly[Side][0]);
							WorkIdx.push_back(Poly[Side][Fan - 1]);
							WorkIdx.push_back(Poly[Side][Fan]);
						}
					}
				}
			}
		}
	}

	int32 EmitVert(int32 WorkVert, const JOULE::Vec3& FaceCentroid)
	{
		constexpr double PosQuant = 1e6;
		const JOULE::Vec3& P = WorkPos[WorkVert];
		const int64 Qx = llround(P(0) * PosQuant);
		const int64 Qy = llround(P(1) * PosQuant);
		const int64 Qz = llround(P(2) * PosQuant);
		const JOULE::Vec3 PQ(Qx / PosQuant, Qy / PosQuant, Qz / PosQuant);

		const FRepCell Rep = RepCellOf(PQ, FaceCentroid);
		const FWeldKey Key{Qx, Qy, Qz, Rep.Canonical};
		const auto Found = Weld.find(Key);
		if (Found != Weld.end())
		{
			return Found->second;
		}

		const int32 Id = static_cast<int32>(OutPos.size());
		Weld.emplace(Key, Id);
		OutPos.push_back(FVector3d(P(0), P(1), P(2)));
		OutSrc.push_back(WorkSrc[WorkVert]);
		OutCtx.push_back(Rep.Emitting);

		return Id;
	}

	void SampleOutputUvs()
	{
		const int32 NumOut = static_cast<int32>(OutPos.size());
		OutUv.assign(NumOut, FVector2f(0, 0));
		OutChart.assign(NumOut, 0);

		std::atomic<int64> Gated{0};
		std::atomic<int64> Local{0};
		std::atomic<int64> Missed{0};

		ParallelFor(NumOut, [this, &Gated, &Local, &Missed](int32 i)
		{
			const JOULE::Vec3 P(OutPos[i].X, OutPos[i].Y, OutPos[i].Z);
			int32 Face;
			JOULE::Vec3 Bary;
			double DistSq;
			const bool bHit = TriBvh.Closest(P, Face, Bary, DistSq);

			JOULE::Vec2 Uv;
			int32 Chart;

			const double GateDist = std::sqrt(DistSq) + Frame.CellW;
			if (bHit && !CutBvh.AnyWithin(P, GateDist * GateDist))
			{
				Uv = UvOfBary(Face, Bary);
				Chart = ChartOf(Face);
				++Gated;
			}
			else
			{
				int32 Cell[3];
				Frame.Unflat(OutCtx[i], Cell);
				const FLocalHit Hit = ProjectLocal(P, Cell);
				if (Hit.Tri >= 0)
				{
					Uv = Hit.Uv;
					Chart = ChartOf(Hit.Tri);
					++Local;
				}
				else if (bHit)
				{
					// Nothing reachable within the flood cap (isolated geometry): the raw hit beats a hole.
					Uv = UvOfBary(Face, Bary);
					Chart = ChartOf(Face);
					++Missed;
				}
				else
				{
					return;
				}
			}

			OutUv[i] = FVector2f(static_cast<float>(Uv(0)), static_cast<float>(Uv(1)));
			OutChart[i] = Chart;
		});

		GateAccepted = Gated.load();
		ContextSampled = Local.load();
		SampleMisses = Missed.load();
	}

	void Run(JOULE::FJOULEResult& Out)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::TransferSideCorrect);

		// Exact uniform relabelling of the octree cut set at the fine depth (FineDepth >= every
		// recorded depth, so nothing falls between lattice planes and nothing drops).
		for (const JOULE::FUniformFace& Face : Cuts.ToUniformSet(Frame.FineRes))
		{
			CutFaces.insert(Face.Cell * 3 + Face.Axis);
		}

		BuildOccupancy();
		BuildCellCharts();
		TriBvh.Build(Target.VRest, Target.F);
		BuildCutFaceTris(Cuts, Frame, CutPts, CutTris);
		CutBvh.Build(CutPts, CutTris);

		// Working mesh = the original, then the fine-side replay of the cuts.
		const int32 OrigVertCount = Orig.Vertices.Num();
		const int32 OrigTriCount = Orig.Indices.Num() / 3;

		WorkPos.resize(OrigVertCount);
		WorkSrc.resize(OrigVertCount);
		for (int32 i = 0; i < OrigVertCount; ++i)
		{
			WorkPos[i] = JOULE::Vec3(Orig.Vertices[i].X, Orig.Vertices[i].Y, Orig.Vertices[i].Z);
			WorkSrc[i].Vertices[0] = i;
			WorkSrc[i].Weights[0] = 1.0f;
		}

		WorkIdx.resize(Orig.Indices.Num());
		for (int32 i = 0; i < Orig.Indices.Num(); ++i)
		{
			WorkIdx[i] = Orig.Indices[i];
		}

		SliceAlongCutPlanes();

		// Weld/tear by the emitting side: every face emits its corners through its own centroid side.
		const int32 FaceCount = static_cast<int32>(WorkIdx.size()) / 3;
		for (int32 Face = 0; Face < FaceCount; ++Face)
		{
			const JOULE::Vec3 Centroid =
				(WorkPos[WorkIdx[3 * Face]] + WorkPos[WorkIdx[3 * Face + 1]] + WorkPos[WorkIdx[3 * Face + 2]]) / 3.0;

			const int32 I0 = EmitVert(WorkIdx[3 * Face], Centroid);
			const int32 I1 = EmitVert(WorkIdx[3 * Face + 1], Centroid);
			const int32 I2 = EmitVert(WorkIdx[3 * Face + 2], Centroid);
			if (I0 != I1 && I1 != I2 && I0 != I2)
			{
				OutIdx.push_back(I0);
				OutIdx.push_back(I1);
				OutIdx.push_back(I2);
			}
		}

		SampleOutputUvs();

		// Per-face chart + the tracked-cell chart validation, now that every vertex carries its sample.
		const int32 OutTriCount = static_cast<int32>(OutIdx.size()) / 3;
		OutTriChart.assign(OutTriCount, 0);
		for (int32 Face = 0; Face < OutTriCount; ++Face)
		{
			const int32 CA = OutChart[OutIdx[3 * Face]];
			const int32 CB = OutChart[OutIdx[3 * Face + 1]];
			const int32 CC = OutChart[OutIdx[3 * Face + 2]];
			OutTriChart[Face] = (CA == CB || CA == CC) ? CA : (CB == CC ? CB : CA);

			int32 Context[3][3];
			Frame.Unflat(OutCtx[OutIdx[3 * Face]], Context[0]);
			Frame.Unflat(OutCtx[OutIdx[3 * Face + 1]], Context[1]);
			Frame.Unflat(OutCtx[OutIdx[3 * Face + 2]], Context[2]);

			if (!ValidateTriCharts(Context))
			{
				if (ChartViolations < GChartViolationLogMax)
				{
					JOULE_LOG(Display, Transfer, "VALIDATE: tri corners span charts %d/%d/%d (cells %lld/%lld/%lld)",
						ChartOfCell(Context[0]), ChartOfCell(Context[1]), ChartOfCell(Context[2]),
						Frame.Flat(Context[0]), Frame.Flat(Context[1]), Frame.Flat(Context[2]));
				}
				++ChartViolations;
			}
		}

		Out.Transfer.Positions.SetNumUninitialized(static_cast<int32>(OutPos.size()));
		Out.Transfer.VertexUVs.SetNumUninitialized(static_cast<int32>(OutUv.size()));
		Out.Transfer.VertexSources.SetNumUninitialized(static_cast<int32>(OutSrc.size()));

		for (int32 i = 0; i < static_cast<int32>(OutPos.size()); ++i)
		{
			Out.Transfer.Positions[i] = OutPos[i];
			Out.Transfer.VertexUVs[i] = OutUv[i];
			Out.Transfer.VertexSources[i] = OutSrc[i];
		}

		Out.Transfer.Indices.SetNumUninitialized(static_cast<int32>(OutIdx.size()));
		for (int32 i = 0; i < static_cast<int32>(OutIdx.size()); ++i)
		{
			Out.Transfer.Indices[i] = OutIdx[i];
		}

		Out.Transfer.FaceChartIndices.SetNumUninitialized(static_cast<int32>(OutTriChart.size()));
		for (int32 i = 0; i < static_cast<int32>(OutTriChart.size()); ++i)
		{
			Out.Transfer.FaceChartIndices[i] = OutTriChart[i];
		}

		JOULE_LOG(Display, Transfer, "Cut-replay transfer (fine res %d, %d cut faces): %d orig tris sliced to %d working tris; %lld verts gated + %lld table-cell samples (%lld misses) -> %d verts, %d tris",
			Frame.FineRes, Cuts.Num(), OrigTriCount, FaceCount,
			static_cast<int64>(GateAccepted), static_cast<int64>(ContextSampled), static_cast<int64>(SampleMisses),
			Out.Transfer.Positions.Num(), Out.Transfer.Indices.Num() / 3);

		if (ChartViolations > 0 || MixedCellCount > 0)
		{
			JOULE_LOG(Display, Transfer, "VALIDATE: %lld cross-chart tris, %lld mixed cells -- membrane holes or stale table entries upstream", static_cast<int64>(ChartViolations), static_cast<int64>(MixedCellCount));
		}
		else
		{
			JOULE_LOG(Display, Transfer, "VALIDATE: chart-consistent (0 cross-chart tris, 0 mixed cells)");
		}
	}
};

static void FillSource(const JOULE::FMesh& Mesh, JOULE::FJOULEResult& Out)
{
	const int32 VertCount = Mesh.NumVerts();
	const int32 FaceCount = Mesh.NumFaces();

	Out.Source.Positions.SetNumUninitialized(VertCount);
	Out.Source.UVs.SetNumUninitialized(VertCount);
	for (int32 Vert = 0; Vert < VertCount; ++Vert)
	{
		Out.Source.Positions[Vert] = FVector3d(Mesh.VRest(Vert, 0), Mesh.VRest(Vert, 1), Mesh.VRest(Vert, 2));
		Out.Source.UVs[Vert] = FVector2f(static_cast<float>(Mesh.V(Vert, 0)), static_cast<float>(Mesh.V(Vert, 1)));
	}

	Out.Source.Indices.SetNumUninitialized(FaceCount * 3);
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		Out.Source.Indices[3 * Tri] = Mesh.F(Tri, 0);
		Out.Source.Indices[3 * Tri + 1] = Mesh.F(Tri, 1);
		Out.Source.Indices[3 * Tri + 2] = Mesh.F(Tri, 2);
	}
}

void JOULE::BackTransfer(const FBuildContext& Ctx, const FJOULEMesh& Orig, FMesh& Final,
                  const FCutPipelineResult& Res, FJOULEResult& Out, bool bValidate)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BackTransfer);
	const double TimeStart = FPlatformTime::Seconds();

	const bool bHaveAtlas = Res.AtlasRest.rows() > 0 && Res.AtlasV.rows() == Res.AtlasRest.rows()
		&& Res.AtlasF.rows() > 0;

	bool bPreInjective = true;

	std::vector<int32> FineChart;
	std::vector<int32> SourceChart;

	if (bHaveAtlas)
	{
		FMesh Atlas;
		Atlas.VRest = Res.AtlasRest;
		Atlas.V = Res.AtlasV;
		Atlas.F = Res.AtlasF;

		FillSource(Atlas, Out);

		const FUnionCoupling UC = BuildUnionCoupling(Ctx, Final, Res);
		const FCutSet& RecordCuts = UC.RecordCuts;
		const FCutSet& CouplingCuts = UC.CouplingCuts;
		const FLatticeFrame& Frame = UC.Frame;
		const std::unordered_set<int64>& TearFaces = UC.TearFaces;
		const VecXi* Chart = Res.AtlasChart.rows() == Res.AtlasV.rows() ? &Res.AtlasChart : nullptr;

		JOULE_LOG(Display, Transfer, "Atlas mesh: %d verts, %d tris; %d recorded + %d collar cut faces (fine res %d)",
			Atlas.NumVerts(), Atlas.NumFaces(), RecordCuts.Num(), CouplingCuts.Num() - RecordCuts.Num(), Frame.FineRes);

		FSideCorrectTransfer Transfer{Orig, Atlas, Chart, Frame, CouplingCuts, TearFaces};
		Transfer.Run(Out);
		FineChart = MoveTemp(Transfer.OutChart);
		SourceChart.assign(Out.Source.UVs.Num(), 0);

		if (Chart)
		{
			for (int32 Vert = 0; Vert < Out.Source.UVs.Num(); ++Vert)
			{
				SourceChart[Vert] = Res.AtlasChart(Vert);
			}
		}

		bPreInjective = Atlas.CheckInversion();
	}
	else if (Res.ChartMeshes.empty())
	{
		FillSource(Final, Out);

		const FUnionCoupling UC = BuildUnionCoupling(Ctx, Final, Res);
		const FCutSet& RecordCuts = UC.RecordCuts;
		const FCutSet& CouplingCuts = UC.CouplingCuts;
		const FLatticeFrame& Frame = UC.Frame;
		const std::unordered_set<int64>& TearFaces = UC.TearFaces;

		FSideCorrectTransfer Transfer{Orig, Final, nullptr, Frame, CouplingCuts, TearFaces};
		Transfer.Run(Out);
		FineChart = MoveTemp(Transfer.OutChart);
		SourceChart.assign(Out.Source.UVs.Num(), 0);

		bPreInjective = Final.CheckInversion();
	}
	else
	{
		int32 CombinedVerts = 0;
		int32 CombinedFaces = 0;
		for (const FMesh& Chart : Res.ChartMeshes)
		{
			CombinedVerts += Chart.NumVerts();
			CombinedFaces += Chart.NumFaces();
		}

		FMesh Combined;
		Combined.VRest.resize(CombinedVerts, 3);
		Combined.V.resize(CombinedVerts, 2);
		Combined.F.resize(CombinedFaces, 3);
		VecXi CombinedChart(CombinedVerts);

		int32 VertBase = 0;
		int32 FaceBase = 0;
		for (int32 ChartIdx = 0; ChartIdx < static_cast<int32>(Res.ChartMeshes.size()); ++ChartIdx)
		{
			const FMesh& Chart = Res.ChartMeshes[ChartIdx];
			Combined.VRest.middleRows(VertBase, Chart.NumVerts()) = Chart.VRest;
			Combined.V.middleRows(VertBase, Chart.NumVerts()) = Chart.V;

			for (int32 Tri = 0; Tri < Chart.NumFaces(); ++Tri)
			{
				Combined.F.row(FaceBase + Tri) = Chart.F.row(Tri).array() + VertBase;
			}

			CombinedChart.segment(VertBase, Chart.NumVerts()).setConstant(ChartIdx);
			VertBase += Chart.NumVerts();
			FaceBase += Chart.NumFaces();
			bPreInjective = bPreInjective && Chart.CheckInversion();
		}

		FillSource(Combined, Out);

		const FUnionCoupling UC = BuildUnionCoupling(Ctx, Final, Res);
		const FCutSet& RecordCuts = UC.RecordCuts;
		const FCutSet& CouplingCuts = UC.CouplingCuts;
		const FLatticeFrame& Frame = UC.Frame;
		const std::unordered_set<int64>& TearFaces = UC.TearFaces;

		JOULE_LOG(Display, Transfer, "Combined %zu charts: %d verts, %d tris; %d recorded + %d collar cut faces (fine res %d)",
			Res.ChartMeshes.size(), Combined.NumVerts(), Combined.NumFaces(), RecordCuts.Num(), CouplingCuts.Num() - RecordCuts.Num(), Frame.FineRes);

		FSideCorrectTransfer Transfer{Orig, Combined, &CombinedChart, Frame, CouplingCuts, TearFaces};
		Transfer.Run(Out);
		FineChart = MoveTemp(Transfer.OutChart);

		SourceChart.resize(Out.Source.UVs.Num());
		for (int32 Vert = 0; Vert < Out.Source.UVs.Num(); ++Vert)
		{
			SourceChart[Vert] = CombinedChart(Vert);
		}
	}

	JOULE_LOG(Display, Transfer, "Project: %.2fs", FPlatformTime::Seconds() - TimeStart);

	PackTransferredCharts(Out, FineChart, SourceChart);

	double MinU =  GTransferInf;
	double MinV =  GTransferInf;
	double MaxU = -GTransferInf;
	double MaxV = -GTransferInf;
	for (const FVector2f& Uv : Out.Transfer.VertexUVs)
	{
		MinU = FMath::Min(MinU, static_cast<double>(Uv.X));
		MaxU = FMath::Max(MaxU, static_cast<double>(Uv.X));
		MinV = FMath::Min(MinV, static_cast<double>(Uv.Y));
		MaxV = FMath::Max(MaxV, static_cast<double>(Uv.Y));
	}

	JOULE_LOG(Display, Transfer, "%d verts, %d tris, bbox u[%.4f,%.4f] v[%.4f,%.4f]",
		Out.Transfer.Positions.Num(), Out.Transfer.Indices.Num() / 3, MinU, MaxU, MinV, MaxV);

	if (bValidate)
	{
		const bool bPre = bPreInjective;
		const bool bPost = OutMapInjective(Out.Transfer.Indices, Out.Transfer.VertexUVs);

		Out.Validation.bValidated = true;
		Out.Validation.bPreInjective = bPre;
		Out.Validation.bPostInjective = bPost;

		JOULE_LOG(Display, Validate, "Pre-transfer injective=%d  post-transfer injective=%d", bPre ? 1 : 0, bPost ? 1 : 0);
	}
}
