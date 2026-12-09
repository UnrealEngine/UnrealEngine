// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Pipeline/Pipeline.h"
#include "JOULECore/Internal/JOULE/Atlas/Pack.h"
#include "JOULECore/Internal/JOULE/Chart/SolvedChartSet.h"
#include "JOULECore/Internal/JOULE/Core/Cancel.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Field/HoistIsland.h"
#include "JOULECore/Internal/JOULE/Field/JouleField.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeFrame.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Mesh/Repair.h"
#include "JOULECore/Internal/JOULE/Mesh/SurfaceVerdict.h"
#include "JOULECore/Internal/JOULE/Partition/ComponentPartition.h"
#include "JOULECore/Internal/JOULE/Partition/GenusPartition.h"
#include "JOULECore/Internal/JOULE/Reduce/Reduce.h"
#include "JOULECore/Internal/JOULE/Solve/Hoist.h"
#include "JOULECore/Internal/JOULE/Solve/ScopeIds.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULECore/Internal/JOULE/Topology/Membrane.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Topology/Tutte.h"
#include "JOULECore/Internal/JOULE/Topology/TutteConditioning.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"
#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <set>
#include <string>
#include <utility>
#include <vector>

static constexpr int32 GMainScopeId = 0;
static constexpr double GTutteCollapsedRel = 1e-12;
static constexpr int32 GTutteReliefSlits = 64;
static constexpr double GTutteRestAreaFloor = 1e-300;

static void EmitFlatAtlas(JOULE::FVizSink* Rec, const JOULE::MatX& V, const JOULE::MatX& Rest, const JOULE::MatXi& F, const JOULE::VecXi& Chart)
{
	if (!Rec || V.rows() == 0)
	{
		return;
	}

	std::vector<int32> ChartOfFace(Chart.size());
	for (int32 i = 0; i < Chart.size(); ++i)
	{
		ChartOfFace[i] = Chart(i);
	}

	Rec->Emit(JOULE::Events::Atlas(V, Rest, F, ChartOfFace));
}

// Pack the main chart and its islands; at the root scope the atlas and its charts are emitted for the viewer
static void PackAndEmitAtlas(const JOULE::FBuildContext& Ctx, JOULE::FSolvedChartSet& Set, JOULE::FVizSink* Rec, const JOULE::FSolveScope& Sc)
{
	std::vector<JOULE::FAtlasCell> Cells;

	const bool bEmitAtlas = Rec && Sc.Parent < 0;
	JOULE::PackAtlas(Set.Main.Mesh, Set.Islands, Set.AtlasV, Set.AtlasRest, Set.AtlasF, Set.AtlasChart, bEmitAtlas ? &Cells : nullptr);

	if (!bEmitAtlas)
	{
		return;
	}

	for (size_t Ci = 0; Ci < Cells.size(); ++Ci)
	{
		const JOULE::FAtlasCell& Cell = Cells[Ci];
		JOULE::FChart& Piece = (Cell.Src < 0) ? Set.Main : Set.Islands[Cell.Src].Chart;

		const int32 Topo = Rec->NewTopo(Piece.Mesh.VRest, Piece.Mesh.F);
		JOULE::EmitFieldConn(Rec, Topo, Ctx, Piece);

		// The slot values anchor a session-less piece on first use: read them off a copy so recording leaves the piece as it is
		std::vector<float> CornerU;
		if (Piece.Field.Session.UState.rows() == 0)
		{
			JOULE::FChart Scratch = Piece.Copy();
			CornerU = JOULE::MatToF32(JOULE::FieldCornerUvSlots(Ctx, Scratch, Scratch.Mesh.V));
		}
		else
		{
			CornerU = JOULE::MatToF32(JOULE::FieldCornerUvSlots(Ctx, Piece, Piece.Mesh.V));
		}

		const int32 Bin = Rec->NextBinId();
		if (Bin >= 0)
		{
			Rec->PutBin(Bin, std::string(reinterpret_cast<const char*>(CornerU.data()), 4 * CornerU.size()));
		}

		const JOULE::FLatticeFrame Frame = Piece.Field.ResolveFrame(Ctx, Piece.Mesh);
		Rec->Emit(JOULE::Events::AtlasChart(static_cast<int32>(Ci), Topo, Cell.S, Cell.Mnx, Cell.Mny, Cell.Offx, Cell.Offy,
		                                    Frame.PMin, Frame.Scale, Bin));

		Set.AtlasCharts.push_back(JOULE::FChartRef{Cell.Src, Topo});
	}

	EmitFlatAtlas(Rec, Set.AtlasV, Set.AtlasRest, Set.AtlasF, Set.AtlasChart);
}

JOULE::EMeshFeatures JOULE::ToInternalMesh(const FJOULEMesh& In, FMesh& OutMesh)
{
	const int32 NumVerts = In.Vertices.Num();
	const int32 NumTris = In.Indices.Num() / 3;

	OutMesh.VRest.resize(NumVerts, 3);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		OutMesh.VRest.row(Vert) << In.Vertices[Vert].X, In.Vertices[Vert].Y, In.Vertices[Vert].Z;
	}

	OutMesh.F.resize(NumTris, 3);
	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		OutMesh.F.row(Tri) << In.Indices[3 * Tri], In.Indices[3 * Tri + 1], In.Indices[3 * Tri + 2];
	}

	OutMesh.V = MatX::Zero(NumVerts, 2);
	OutMesh.Origin.resize(NumVerts);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		OutMesh.Origin(Vert) = Vert;
	}

	// Reduce reads only the rest positions and faces, and builds the features of its own output
	return OutMesh.ValidateRest();
}

void JOULE::RepairAndReduce(const FBuildContext& Ctx, FMesh& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::RepairAndReduce);

	const FJOULEConfig& Settings = Ctx.Config;

	FReduceOptions Options;
	Options.MaxError = Settings.Reduce.MaxError;
	Options.FeatureSpreadDeg = Settings.Reduce.FeatureSpreadDeg;
	Options.FeatureFacesPerRegion = Settings.Reduce.FeatureFacesPerRegion;
	Options.ClusterCells = Settings.Reduce.ClusterCells;
	Options.ClusterMinComponentFaces = Settings.Reduce.ClusterMinComponentFaces;
	Options.Mode = Settings.Reduce.Mode;

	ReduceMesh(Mesh, Options);

	ValidatePinches(Mesh, "pipeline: after reduce");
}

/** Faces Tutte squeezed flat below double precision, and the one squeezed most against its rest area */
static int32 CollapsedTutteFaces(const JOULE::FMesh& Mesh, int32& OutWorst)
{
	const int32 NumFaces = Mesh.NumFaces();
	std::vector<double> UvArea(NumFaces);
	double UvSum = 0.0;
	for (int32 Tri = 0; Tri < NumFaces; ++Tri)
	{
		const JOULE::Vec2 A = Mesh.V.row(Mesh.F(Tri, 0)).transpose();
		const JOULE::Vec2 E1 = JOULE::Vec2(Mesh.V.row(Mesh.F(Tri, 1)).transpose()) - A;
		const JOULE::Vec2 E2 = JOULE::Vec2(Mesh.V.row(Mesh.F(Tri, 2)).transpose()) - A;
		UvArea[Tri] = 0.5 * (E1.x() * E2.y() - E1.y() * E2.x());
		UvSum += std::abs(UvArea[Tri]);
	}

	const double Floor = GTutteCollapsedRel * UvSum / std::max(1, NumFaces);
	int32 Collapsed = 0;
	double WorstRatio = std::numeric_limits<double>::max();
	OutWorst = INDEX_NONE;
	for (int32 Tri = 0; Tri < NumFaces; ++Tri)
	{
		if (!(UvArea[Tri] > Floor))
		{
			++Collapsed;
		}

		const double Ratio = UvArea[Tri] / std::max(Mesh.TriArea(Tri), GTutteRestAreaFloor);
		if (Ratio < WorstRatio)
		{
			WorstRatio = Ratio;
			OutWorst = Tri;
		}
	}

	return Collapsed;
}

/** Slit from the boundary to the face so its protrusion unrolls; kept only while the chart stays planar */
static bool ReliefSlit(const JOULE::FBuildContext& Ctx, JOULE::FChart& Chart, int32 Face)
{
	const JOULE::FMesh& Mesh = Chart.Mesh;
	std::set<int32> Boundary;
	for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
	{
		if (Mesh.BoundaryVert[Vert])
		{
			Boundary.insert(Vert);
		}
	}

	int32 Tip = INDEX_NONE;
	for (int32 Corner = 0; Corner < 3 && Tip == INDEX_NONE; ++Corner)
	{
		Tip = Mesh.BoundaryVert[Mesh.F(Face, Corner)] ? INDEX_NONE : Mesh.F(Face, Corner);
	}

	if (Tip == INDEX_NONE || Boundary.empty())
	{
		return false;
	}

	const std::vector<int32> Path = JOULE::DijkstraPath(Mesh, {Tip}, Boundary, {});
	if (Path.size() < 2)
	{
		return false;
	}

	std::set<JOULE::FUEdge> Arc;
	for (size_t i = 0; i + 1 < Path.size(); ++i)
	{
		Arc.insert(JOULE::MakeUEdge(Path[i], Path[i + 1]));
	}

	const JOULE::FVoxelGrid Frame = JOULE::GridFrameOf(Ctx, Chart);
	JOULE::FChart Trial = Chart.Copy();
	JOULE::GenusTearAlongArc(Trial, Arc, JOULE::SampleVoxels(Trial.Mesh, Frame.PMin, Frame.Scale, Frame.Res));
	if (!JOULE::IsPlanarChart(Trial.Mesh) || JOULE::BoundaryLoops(Trial.Mesh).size() > JOULE::BoundaryLoops(Mesh).size())
	{
		return false;
	}

	std::vector<std::array<JOULE::Vec3, 2>> Segments;
	for (const JOULE::FUEdge& Edge : Arc)
	{
		Segments.push_back({Mesh.VRest.row(Edge.U).transpose(), Mesh.VRest.row(Edge.V).transpose()});
	}

	Chart.Replace(std::move(Trial));
	for (const std::array<JOULE::Vec3, 2>& Segment : Segments)
	{
		Chart.Topology.AddOffGridSegment(Segment);
	}

	Chart.Field.Invalidate(JOULE::EFieldInvalidate::CutsWithRefine);

	return true;
}

// The single-chart solve: Tutte init, conditioning, cut loop + hoist, and the sever recursion over the pieces
static JOULE::FChartOutcome RunChart(const JOULE::FBuildContext& Ctx, JOULE::FSolvedChartSet&& Set, const JOULE::FCutPipelineParams& Params,
                                     int32 SeverDepth, JOULE::FVizSink* Rec, const JOULE::FSolveScope& Scope)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::RunChart);

	JOULE::FChartOutcome Out;
	Out.Set = std::move(Set);
	JOULE::FChart& Chart = Out.Set.Main;

	Chart.Mesh.bConditionFeatures = true;
	JOULE::EInitTutte Init = JOULE::InitTutte(Chart.Mesh);

	if (Init == JOULE::EInitTutte::Ok && JOULE::ConformTutteConditioning(Chart) > 0)
	{
		Init = JOULE::InitTutte(Chart.Mesh);
	}

	// Squeezed past double precision the solve cannot start: relief slits until Tutte holds every face
	int32 Worst = INDEX_NONE;
	int32 Slits = 0;
	while (Init == JOULE::EInitTutte::Ok && Slits < GTutteReliefSlits && CollapsedTutteFaces(Chart.Mesh, Worst) > 0 && ReliefSlit(Ctx, Chart, Worst))
	{
		++Slits;
		Init = JOULE::InitTutte(Chart.Mesh);
	}

	if (Slits > 0)
	{
		JOULE_LOG(Display, Init, "Relief slits: %d", Slits);
	}

	// Solve entry: re-grade badly shaped faces before the first relax; the ops keep the Tutte embedding valid
	if (Init == JOULE::EInitTutte::Ok)
	{
		const JOULE::FSolveEntryFrame Frame = JOULE::SolveEntryFrameOf(Ctx, Chart);
		const JOULE::FSolveEntryStats Stats = JOULE::ConditionSolveEntry(Chart, Frame);
		JOULE_LOG(Display, Init, "Solve-entry conditioning: %d flips, %d collapses over %d bad face(s), worst q %.3g",
		          Stats.Flips, Stats.Collapses, Stats.BadBefore, Stats.MinQBefore);
	}

	switch (Init)
	{
	case JOULE::EInitTutte::Ok:
		break;
	case JOULE::EInitTutte::NoBoundary:
		Out.Status = JOULE::EStageStatus::InitFailed;
		Out.Error = TEXT("init: the chart has no boundary loop");
		return Out;
	default:
		Out.Status = JOULE::EStageStatus::InitFailed;
		Out.Error = TEXT("init: the Tutte system could not be solved");
		return Out;
	}

	std::vector<JOULE::FChart> Severed;

	JOULE::FHoistResult Hoist = JOULE::OptimizeWithHoist(
		Ctx, Chart, Params.MaxCuts, Params.GeomIter, Params.ProbeIters,
		Params.Thres, Params.WScaf, &Severed, SeverDepth, Rec, Scope
	);

	Out.Set.Islands = std::move(Hoist.Islands);
	Out.Set.IslandTraces = std::move(Hoist.IslandTraces);

	if (JOULE::CancelRequested(Ctx))
	{
		Out.Status = JOULE::EStageStatus::Cancelled;
		Out.Error = TEXT("cancelled: solve");
		return Out;
	}

	if (Severed.empty())
	{
		Out.Set.Traces.push_back(std::move(Hoist.Main));
		PackAndEmitAtlas(Ctx, Out.Set, Rec, Scope);

		if (Rec && Scope.Parent < 0 && Ctx.Config.Hoist.bEnabled)
		{
			Rec->Emit(JOULE::Events::HoistDone(static_cast<int32>(Out.Set.Traces[0].Slits.size()), static_cast<int32>(Out.Set.Islands.size())));
		}
	}
	else
	{
		JOULE_LOG(Display, Sever, "Chart split into %zu sub-charts (depth %d) -> solving each", Severed.size(), SeverDepth);

		std::vector<JOULE::MatX> AtlasVs;
		std::vector<JOULE::MatX> AtlasRests;
		std::vector<JOULE::MatXi> AtlasFs;
		std::vector<JOULE::VecXi> AtlasCharts;
		int32 SubIndex = 0;
		Out.Set.SeverSlits += static_cast<int32>(Hoist.Main.Slits.size());

		for (JOULE::FChart& Sub : Severed)
		{
			JOULE::FSolvedChartSet SubSet;
			SubSet.Main = std::move(Sub);
			SubSet.SourceBoundary = Out.Set.SourceBoundary;

			JOULE::FSolveScope SubScope;
			SubScope.Id = Scope.Ids->Alloc();
			SubScope.Parent = Scope.Id;
			SubScope.Depth = Scope.Depth + 1;
			SubScope.Label = "sever sub " + std::to_string(SubIndex++);
			SubScope.Ids = Scope.Ids;

			JOULE::FChartOutcome SubOutcome = RunChart(Ctx, std::move(SubSet), Params, SeverDepth + 1, Rec, SubScope);
			if (SubOutcome.Status != JOULE::EStageStatus::Ok)
			{
				Out.Status = SubOutcome.Status;
				Out.Error = SubOutcome.Error;
				return Out;
			}

			JOULE::FSolvedChartSet& Result = SubOutcome.Set;
			if (!Result.ChartMeshes.empty())
			{
				for (JOULE::FChart& ChartMesh : Result.ChartMeshes)
				{
					Out.Set.ChartMeshes.push_back(std::move(ChartMesh));
				}
			}
			else
			{
				Out.Set.ChartMeshes.push_back(std::move(Result.Main));
			}

			for (JOULE::FCutTrace& Trace : Result.Traces)
			{
				Out.Set.Traces.push_back(std::move(Trace));
			}

			Out.Set.SeverSlits += Result.SeverSlits;
			for (JOULE::FHoistIsland& Island : Result.Islands)
			{
				Out.Set.Islands.push_back(std::move(Island));
			}

			for (JOULE::FCutTrace& Trace : Result.IslandTraces)
			{
				Out.Set.IslandTraces.push_back(std::move(Trace));
			}

			if (Result.AtlasV.rows() > 0)
			{
				AtlasVs.push_back(std::move(Result.AtlasV));
				AtlasRests.push_back(std::move(Result.AtlasRest));
				AtlasFs.push_back(std::move(Result.AtlasF));
				AtlasCharts.push_back(std::move(Result.AtlasChart));
			}
		}

		if (!AtlasVs.empty())
		{
			JOULE::PackCharts(AtlasVs, AtlasRests, AtlasFs, AtlasCharts, Out.Set.AtlasV, Out.Set.AtlasRest, Out.Set.AtlasF, Out.Set.AtlasChart);
		}
		else
		{
			Out.Set.AtlasV = JOULE::MatX();
			Out.Set.AtlasRest = JOULE::MatX();
			Out.Set.AtlasF = JOULE::MatXi();
			Out.Set.AtlasChart = JOULE::VecXi();
		}

		Out.Set.AtlasCharts.clear();

		if (Rec && Scope.Parent < 0 && Ctx.Config.Hoist.bEnabled)
		{
			int32 TotalSlits = Out.Set.SeverSlits;
			for (const JOULE::FCutTrace& Trace : Out.Set.Traces)
			{
				TotalSlits += static_cast<int32>(Trace.Slits.size());
			}

			EmitFlatAtlas(Rec, Out.Set.AtlasV, Out.Set.AtlasRest, Out.Set.AtlasF, Out.Set.AtlasChart);
			Rec->Emit(JOULE::Events::HoistDone(TotalSlits, static_cast<int32>(Out.Set.Islands.size())));
		}
	}

	if (Rec && Scope.Id > 0)
	{
		Rec->Emit(JOULE::Events::ScopeEnd(Scope.Id));
	}

	return Out;
}

// One partition chart solved as a set of its own; its viz ids come from a lane of its own so they do not depend on the worker
static JOULE::FChartOutcome RunChartJob(const JOULE::FBuildContext& Ctx, std::vector<JOULE::FChart>& Charts, int32 Index,
                                        const JOULE::FCutPipelineParams& Params, int32 Root, const JOULE::FSourceBoundary& SourceBoundary,
                                        JOULE::FVizSink* Rec)
{
	JOULE::FChart& Chart = Charts[Index];
	if (JOULE::CancelRequested(Ctx))
	{
		JOULE::FChartOutcome Cancelled;
		Cancelled.Status = JOULE::EStageStatus::Cancelled;
		Cancelled.Error = TEXT("cancelled: between charts");
		return Cancelled;
	}

	JOULE_LOG(Display, Partition, "Chart %d/%zu (V=%d F=%d)", Index + 1, Charts.size(), Chart.Mesh.NumVerts(), Chart.Mesh.NumFaces());

	JOULE::FScopeIdAllocator LaneIds(Index);
	JOULE::FSolveScope ChartScope;
	ChartScope.Id = LaneIds.Alloc();
	ChartScope.Parent = Root;
	ChartScope.Depth = 1;
	ChartScope.Label = "partition " + std::to_string(Index + 1) + "/" + std::to_string(Charts.size());
	ChartScope.Chart = Index;
	ChartScope.Ids = &LaneIds;

	JOULE::FSolvedChartSet Set;
	Set.Main = std::move(Chart);
	Set.SourceBoundary = SourceBoundary;

	return RunChart(Ctx, std::move(Set), Params, 0, Rec, ChartScope);
}

struct FChartWorkerContext
{
	/** The sink this worker's charts record into */
	JOULE::FVizSink* Sink = nullptr;
};

struct FMoreFaces
{
	bool operator()(int32 A, int32 B) const
	{
		const int32 FacesA = Charts[A].Mesh.NumFaces();
		const int32 FacesB = Charts[B].Mesh.NumFaces();

		return FacesA > FacesB || (FacesA == FacesB && A < B);
	}

	/** Charts ranked by descending face count */
	const std::vector<JOULE::FChart>& Charts;
};

static void RunChartJobsParallel(const JOULE::FBuildContext& Ctx, std::vector<JOULE::FChart>& Charts, const JOULE::FCutPipelineParams& Params,
                                 int32 Root, const JOULE::FSourceBoundary& SourceBoundary, JOULE::FVizSink* Rec, int32 NumWorkers,
                                 std::vector<JOULE::FChartOutcome>& Results)
{
	const int32 NumCharts = static_cast<int32>(Charts.size());
	JOULE_LOG(Display, Partition, "Dispatch: %d charts on %d workers", NumCharts, NumWorkers);

	// Longest charts first
	std::vector<int32> Order(NumCharts);
	std::iota(Order.begin(), Order.end(), 0);
	std::sort(Order.begin(), Order.end(), FMoreFaces{Charts});

	TArray<FChartWorkerContext> Workers;
	Workers.SetNum(NumWorkers);
	for (FChartWorkerContext& Worker : Workers)
	{
		Worker.Sink = Rec;
	}

	ParallelForWithExistingTaskContext(TEXT("JOULE.Charts"), MakeArrayView(Workers), NumCharts, 1, [&](FChartWorkerContext& Worker, int32 Slot)
	{
		const int32 Index = Order[Slot];
		Results[Index] = RunChartJob(Ctx, Charts, Index, Params, Root, SourceBoundary, Worker.Sink);
	}, EParallelForFlags::Unbalanced);
}

// The charts' sets into one: finals and their traces in chart order, islands and their traces, the atlases packed together
static void MergeChartResults(std::vector<JOULE::FChartOutcome>& Results, JOULE::FSolvedChartSet& Out, int32& TotalSlits)
{
	std::vector<JOULE::MatX> AtlasVs;
	std::vector<JOULE::MatX> AtlasRests;
	std::vector<JOULE::MatXi> AtlasFs;
	std::vector<JOULE::VecXi> AtlasCharts;

	for (JOULE::FChartOutcome& Outcome : Results)
	{
		JOULE::FSolvedChartSet& ChartSet = Outcome.Set;

		for (JOULE::FCutTrace& Trace : ChartSet.Traces)
		{
			TotalSlits += static_cast<int32>(Trace.Slits.size());
			Out.Traces.push_back(std::move(Trace));
		}

		TotalSlits += ChartSet.SeverSlits;
		Out.SeverSlits += ChartSet.SeverSlits;

		for (JOULE::FHoistIsland& Island : ChartSet.Islands)
		{
			Out.Islands.push_back(std::move(Island));
		}

		for (JOULE::FCutTrace& Trace : ChartSet.IslandTraces)
		{
			Out.IslandTraces.push_back(std::move(Trace));
		}

		if (ChartSet.AtlasV.rows() > 0)
		{
			AtlasVs.push_back(std::move(ChartSet.AtlasV));
			AtlasRests.push_back(std::move(ChartSet.AtlasRest));
			AtlasFs.push_back(std::move(ChartSet.AtlasF));
			AtlasCharts.push_back(std::move(ChartSet.AtlasChart));
		}

		if (!ChartSet.ChartMeshes.empty())
		{
			for (JOULE::FChart& ChartMesh : ChartSet.ChartMeshes)
			{
				Out.ChartMeshes.push_back(std::move(ChartMesh));
			}
		}
		else
		{
			Out.ChartMeshes.push_back(std::move(ChartSet.Main));
		}
	}

	if (!AtlasVs.empty())
	{
		JOULE::PackCharts(AtlasVs, AtlasRests, AtlasFs, AtlasCharts, Out.AtlasV, Out.AtlasRest, Out.AtlasF, Out.AtlasChart);
	}
}

JOULE::FChartOutcome JOULE::RunCutPipeline(const FBuildContext& Ctx, FChart&& Chart, const FCutPipelineParams& Params, FVizSink* Rec)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::RunCutPipeline);

	FChartOutcome Out;
	FSolvedChartSet Set;
	Set.Main = std::move(Chart);

	// The run's viz scope ids: the main scope is 0, nested scopes count from 1
	FScopeIdAllocator Ids;
	FSolveScope MainScope;
	MainScope.Id = GMainScopeId;
	MainScope.Ids = &Ids;

	if (Rec)
	{
		Rec->Emit(Events::MeshRes("src", Set.Main.Mesh.NumVerts(), Set.Main.Mesh.NumFaces()));
	}

	const double ReduceStart = FPlatformTime::Seconds();
	RepairAndReduce(Ctx, Set.Main.Mesh);
	Set.Main.Field.Invalidate(EFieldInvalidate::TopologyChanged);
	Set.ReduceSeconds = FPlatformTime::Seconds() - ReduceStart;

	if (CancelRequested(Ctx))
	{
		Out.Status = EStageStatus::Cancelled;
		Out.Error = TEXT("cancelled: after reduce");
		return Out;
	}

	Set.SourceBoundary.Edges = BoundaryEdgePositions(Set.Main.Mesh);

	if (Rec)
	{
		Rec->Emit(Events::MeshRes("reduced", Set.Main.Mesh.NumVerts(), Set.Main.Mesh.NumFaces()));
	}

	Set.Main.Lattice(Ctx);

	if (CancelRequested(Ctx))
	{
		Out.Status = EStageStatus::Cancelled;
		Out.Error = TEXT("cancelled: after the lattice build");
		return Out;
	}

	// Planar already: genus zero over a manifold boundary, holes allowed
	if (IsPlanarChart(Set.Main.Mesh))
	{
		return RunChart(Ctx, std::move(Set), Params, 0, Rec, MainScope);
	}

	// Not a disk: components apart, every component to a disk (or disks)
	std::vector<FChart> Charts;
	{
		std::vector<FChart> Components = PartitionComponents(Ctx, Set.Main);

		if (Components.empty())
		{
			Charts = PartitionGenus(Ctx, Set.Main, Rec);
		}
		else
		{
			for (FChart& Component : Components)
			{
				std::vector<FChart> ComponentCharts = PartitionGenus(Ctx, Component, Rec);

				for (FChart& ComponentChart : ComponentCharts)
				{
					Charts.push_back(std::move(ComponentChart));
				}
			}
		}
	}

	for (int32 c = 0; c < static_cast<int32>(Charts.size()); ++c)
	{
		const std::string Label = "pipeline: chart " + std::to_string(c) + " post-partition";
		ValidatePinches(Charts[c].Mesh, Label.c_str());
	}

	if (Rec && Charts.size() >= 2)
	{
		for (size_t i = 0; i < Charts.size(); ++i)
		{
			const int32 ChartTopo = Rec->NewTopo(Charts[i].Mesh.VRest, Charts[i].Mesh.F);
			Rec->Emit(Events::Chart(static_cast<int32>(i), static_cast<int32>(Charts.size()), ChartTopo,
			                        Charts[i].Mesh.NumVerts(), Charts[i].Mesh.NumFaces()));
		}
	}

	// A single chart takes the main's place and solves as the main
	if (Charts.size() <= 1)
	{
		if (!Charts.empty())
		{
			Set.Main.Replace(std::move(Charts[0]));
		}

		return RunChart(Ctx, std::move(Set), Params, 0, Rec, MainScope);
	}

	int32 TotalSlits = 0;

	const int32 Root = Ids.Alloc();
	if (Rec)
	{
		Rec->Emit(Events::Scope(Root, -1, 0, "partitions (" + std::to_string(Charts.size()) + ")"));
	}

	FDropDoneSink ChartFilter(Rec);
	FVizSink* ChartRec = Rec ? &ChartFilter : nullptr;

	std::vector<FChartOutcome> Results(Charts.size());
	const int32 NumWorkers = std::clamp(Ctx.Config.Run.MaxConcurrentCharts, 1, static_cast<int32>(Charts.size()));

	if (NumWorkers <= 1)
	{
		for (int32 i = 0; i < static_cast<int32>(Charts.size()); ++i)
		{
			Results[i] = RunChartJob(Ctx, Charts, i, Params, Root, Set.SourceBoundary, ChartRec);
		}
	}
	else
	{
		RunChartJobsParallel(Ctx, Charts, Params, Root, Set.SourceBoundary, ChartRec, NumWorkers, Results);
	}

	// The first failed chart names the failure
	for (int32 i = 0; i < static_cast<int32>(Results.size()); ++i)
	{
		if (Results[i].Status != EStageStatus::Ok)
		{
			Out.Status = Results[i].Status;
			Out.Error = FString::Printf(TEXT("chart %d: %s"), i, *Results[i].Error);
			return Out;
		}
	}

	MergeChartResults(Results, Set, TotalSlits);

	EmitFlatAtlas(Rec, Set.AtlasV, Set.AtlasRest, Set.AtlasF, Set.AtlasChart);

	JOULE_LOG(Display, Partition, "Done: %zu charts, %d slits total, %zu islands", Set.ChartMeshes.size(), TotalSlits, Set.Islands.size());

	if (Rec)
	{
		Rec->Emit(Events::HoistDone(TotalSlits, static_cast<int32>(Set.Islands.size())));
	}

	Out.Set = std::move(Set);

	return Out;
}
