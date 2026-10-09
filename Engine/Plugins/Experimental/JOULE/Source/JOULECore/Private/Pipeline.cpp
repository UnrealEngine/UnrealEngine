// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Pipeline.h"
#include "JOULECore/Internal/JOULE/Atlas/Pack.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Repair.h"
#include "JOULECore/Internal/JOULE/Partition/ComponentPartition.h"
#include "JOULECore/Internal/JOULE/Partition/GenusPartition.h"
#include "JOULECore/Internal/JOULE/Reduce/Reduce.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Topology/Tutte.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "JOULE/Core/JouleConfig.h"
#include "Async/ParallelFor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"

#include <algorithm>
#include <exception>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

static void EmitFlatAtlas(JOULE::FVizSink* Rec, const JOULE::MatX& V, const JOULE::MatX& Rest, const JOULE::MatXi& F, const JOULE::VecXi& Chart)
{
	if (!Rec || V.rows() == 0)
	{
		return;
	}

	std::vector<int32> ChartIds(Chart.size());

	for (int32 i = 0; i < Chart.size(); ++i)
	{
		ChartIds[i] = Chart(i);
	}

	Rec->Emit(JOULE::Events::Atlas(V, Rest, F, ChartIds));
}


static JOULE::FCutPipelineResult RunChart(const JOULE::FBuildContext& Ctx, JOULE::FMesh& Mesh,
                                   const JOULE::FCutPipelineParams& Params, int32 SeverDepth = 0,
                                   JOULE::FVizSink* Rec = nullptr, JOULE::FSolveScope Scope = {})
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::RunChart);

	JOULE::FCutPipelineResult Out;

	Mesh.Field.Build = &Ctx;
	Mesh.bConditionFeatures = true;
	InitTutte(Mesh);

	if (ConformTutteConditioning(Mesh) > 0)
	{
		InitTutte(Mesh);
	}

	// TODO: This should just be re-injected into the work loop
	std::vector<JOULE::FMesh> Severed;

	JOULE::FHoistResult Hoist = JOULE::OptimizeWithHoist(
		Ctx, Mesh, Params.MaxCuts, Params.GeomIter, Params.ProbeIters,
	    Params.Thres, Params.WScaf, &Severed, SeverDepth, Rec, Scope
	);

	Out.Trace = std::move(Hoist.Main);
	Out.Islands = std::move(Hoist.Islands);
	Out.AtlasV = std::move(Hoist.AtlasV);
	Out.AtlasRest = std::move(Hoist.AtlasRest);
	Out.AtlasF = std::move(Hoist.AtlasF);
	Out.AtlasChart = std::move(Hoist.AtlasChart);
	Out.AtlasCharts = std::move(Hoist.AtlasCharts);

	if (!Severed.empty())
	{
		JOULE_LOG(Display, Sever, "Chart split into %zu sub-charts (depth %d) -> solving each", Severed.size(), SeverDepth);

		std::vector<JOULE::MatX> AtlasVs;
		std::vector<JOULE::MatX> AtlasRests;
		std::vector<JOULE::MatXi> AtlasFs;
		std::vector<JOULE::VecXi> AtlasCharts;
		int32 SubIndex = 0;

		for (JOULE::FMesh& Sub : Severed)
		{
			Sub.Field.Res = Params.Res;

			JOULE::FCutPipelineResult SubResult = RunChart(
				Ctx, Sub, Params, SeverDepth + 1, Rec,
				JOULE::FSolveScope{JOULE::AllocScope(), Scope.Id, Scope.Depth + 1, "sever sub " + std::to_string(SubIndex++)}
			);

			if (!SubResult.ChartMeshes.empty())
			{
				for (JOULE::FMesh& ChartMesh : SubResult.ChartMeshes)
				{
					Out.ChartMeshes.push_back(std::move(ChartMesh));
				}
			}
			else
			{
				Out.ChartMeshes.push_back(std::move(Sub));
			}

			for (JOULE::FHoistIsland& Island : SubResult.Islands)
			{
				Out.Islands.push_back(std::move(Island));
			}

			if (SubResult.AtlasV.rows() > 0)
			{
				AtlasVs.push_back(std::move(SubResult.AtlasV));
				AtlasRests.push_back(std::move(SubResult.AtlasRest));
				AtlasFs.push_back(std::move(SubResult.AtlasF));
				AtlasCharts.push_back(std::move(SubResult.AtlasChart));
			}
		}

		if (!AtlasVs.empty())
		{
			JOULE::PackCharts(AtlasVs, AtlasRests, AtlasFs, AtlasCharts, Out.AtlasV, Out.AtlasRest, Out.AtlasF, Out.AtlasChart);
		}
		else
		{
			Out.AtlasV = JOULE::MatX();
			Out.AtlasRest = JOULE::MatX();
			Out.AtlasF = JOULE::MatXi();
			Out.AtlasChart = JOULE::VecXi();
		}

		Out.AtlasCharts.clear();

		if (Rec && Scope.Parent < 0 && Ctx.Config.Hoist.bEnabled)
		{
			EmitFlatAtlas(Rec, Out.AtlasV, Out.AtlasRest, Out.AtlasF, Out.AtlasChart);
			Rec->Emit(JOULE::Events::HoistDone(static_cast<int32>(Out.Trace.Slits.size()), static_cast<int32>(Out.Islands.size())));
		}
	}

	if (Rec && Scope.Id > 0)
	{
		Rec->Emit(JOULE::Events::ScopeEnd(Scope.Id));
	}

	return Out;
}

static JOULE::FCutPipelineResult RunChartJob(const JOULE::FBuildContext& Ctx, std::vector<JOULE::FMesh>& Charts, size_t Index,
                                             const JOULE::FCutPipelineParams& Params, int32 Root, JOULE::FVizSink* Rec)
{
	JOULE::FMesh& Chart = Charts[Index];
	Chart.Field.Res = Params.Res;
	JOULE_LOG(Display, Partition, "Chart %zu/%zu (V=%d F=%d)", Index + 1, Charts.size(), Chart.NumVerts(), Chart.NumFaces());

	JOULE::FSolveScope ChartScope{JOULE::AllocScope(), Root, 1, "partition " + std::to_string(Index + 1) + "/" + std::to_string(Charts.size())};
	ChartScope.Chart = static_cast<int32>(Index);

	return RunChart(Ctx, Chart, Params, 0, Rec, ChartScope);
}

struct FChartWorker
{
};

struct FMoreFaces
{
	bool operator()(int32 A, int32 B) const
	{
		const int32 FacesA = Charts[A].NumFaces();
		const int32 FacesB = Charts[B].NumFaces();

		return FacesA > FacesB || (FacesA == FacesB && A < B);
	}

	/** Charts ranked by descending face count */
	const std::vector<JOULE::FMesh>& Charts;
};

static void RunChartJobsParallel(const JOULE::FBuildContext& Ctx, std::vector<JOULE::FMesh>& Charts, const JOULE::FCutPipelineParams& Params,
                                 int32 Root, JOULE::FVizSink* Rec, int32 NumWorkers, std::vector<JOULE::FCutPipelineResult>& Results)
{
	const int32 NumCharts = static_cast<int32>(Charts.size());
	JOULE_LOG(Display, Partition, "Dispatch: %d charts on %d workers", NumCharts, NumWorkers);

	// Longest charts first
	std::vector<int32> Order(NumCharts);
	std::iota(Order.begin(), Order.end(), 0);
	std::sort(Order.begin(), Order.end(), FMoreFaces{Charts});

	std::vector<std::exception_ptr> Errors(NumCharts);
	TArray<FChartWorker> Workers;
	Workers.SetNum(NumWorkers);

	ParallelForWithExistingTaskContext(TEXT("JOULE.Charts"), MakeArrayView(Workers), NumCharts, 1, [&](FChartWorker&, int32 Slot)
	{
		const int32 Index = Order[Slot];
		JOULE::FScopeIdLane Lane(Index);
		JOULE::FAmbientVizScope Ambient(Rec);

		try
		{
			Results[Index] = RunChartJob(Ctx, Charts, Index, Params, Root, Rec);
		}
		catch (...)
		{
			Errors[Index] = std::current_exception();
		}
	}, EParallelForFlags::Unbalanced);

	// Rethrow on the caller, first chart first
	for (int32 i = 0; i < NumCharts; ++i)
	{
		if (Errors[i])
		{
			std::rethrow_exception(Errors[i]);
		}
	}
}

static void MergeChartResults(std::vector<JOULE::FMesh>& Charts, std::vector<JOULE::FCutPipelineResult>& Results,
                              JOULE::FCutPipelineResult& Out, int32& TotalSlits)
{
	std::vector<JOULE::MatX> AtlasVs;
	std::vector<JOULE::MatX> AtlasRests;
	std::vector<JOULE::MatXi> AtlasFs;
	std::vector<JOULE::VecXi> AtlasCharts;

	for (size_t i = 0; i < Charts.size(); ++i)
	{
		JOULE::FCutPipelineResult& ChartResult = Results[i];
		TotalSlits += static_cast<int32>(ChartResult.Trace.Slits.size());

		if (i == 0)
		{
			Out.Trace = ChartResult.Trace;
		}

		for (JOULE::FHoistIsland& Island : ChartResult.Islands)
		{
			Out.Islands.push_back(std::move(Island));
		}

		if (ChartResult.AtlasV.rows() > 0)
		{
			AtlasVs.push_back(std::move(ChartResult.AtlasV));
			AtlasRests.push_back(std::move(ChartResult.AtlasRest));
			AtlasFs.push_back(std::move(ChartResult.AtlasF));
			AtlasCharts.push_back(std::move(ChartResult.AtlasChart));
		}

		if (!ChartResult.ChartMeshes.empty())
		{
			for (JOULE::FMesh& ChartMesh : ChartResult.ChartMeshes)
			{
				Out.ChartMeshes.push_back(std::move(ChartMesh));
			}
		}
		else
		{
			Out.ChartMeshes.push_back(std::move(Charts[i]));
		}
	}

	if (!AtlasVs.empty())
	{
		JOULE::PackCharts(AtlasVs, AtlasRests, AtlasFs, AtlasCharts, Out.AtlasV, Out.AtlasRest, Out.AtlasF, Out.AtlasChart);
	}
}

void JOULE::RepairAndReduce(const FBuildContext& Ctx, FMesh& Mesh, int32 Res)
{
	Mesh.Field.Build = &Ctx;

	const FJOULEConfig& Settings = Ctx.Config;

	if (!Settings.Reduce.bEnabled)
	{
		JOULE_LOG(Warning, Pipeline, "bReduce=0: front half skipped (the legacy repair-only path is retired)");
		return;
	}

	if (Settings.Reduce.TargetNV >= 0)
	{
		JOULE_LOG(Warning, Pipeline, "ReduceTargetNV=%d is retired; reducing to the error-bounded frontier", Settings.Reduce.TargetNV);
	}

	Mesh.Field.Res = Res;

	FReduceOptions Options;
	Options.MaxError = Settings.Reduce.MaxError;
	Options.FeatureSpreadDeg = Settings.Reduce.FeatureSpreadDeg;
	Options.FeatureFacesPerRegion = Settings.Reduce.FeatureFacesPerRegion;

	ReduceMesh(Mesh, Options);
	
	ValidatePinches(Mesh, "pipeline: after reduce");
}

JOULE::FCutPipelineResult JOULE::RunCutPipeline(const FBuildContext& Ctx, FMesh& Mesh, const FCutPipelineParams& Params, FVizSink* Rec)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::RunCutPipeline);

	FAmbientVizScope AmbientViz(Rec);
	Mesh.Field.Build = &Ctx;

	if (Rec)
	{
		Rec->Emit(Events::MeshRes("src", Mesh.NumVerts(), Mesh.NumFaces()));
	}

	const double ReduceStart = FPlatformTime::Seconds();
	RepairAndReduce(Ctx, Mesh, Params.Res);
	const double ReduceSeconds = FPlatformTime::Seconds() - ReduceStart;

	Mesh.Field.SourceBoundaryEdges = BoundaryEdgePositions(Mesh);

	if (Rec)
	{
		Rec->Emit(Events::MeshRes("reduced", Mesh.NumVerts(), Mesh.NumFaces()));
	}

	GetOrBuildLattice(Mesh);

	if (MeshIsDiskWeak(Mesh))
	{
		FCutPipelineResult Out = RunChart(Ctx, Mesh, Params, 0, Rec);
		Out.ReduceSeconds = ReduceSeconds;

		return Out;
	}

	std::vector<FMesh> Charts;
	{
		std::vector<FMesh> Components = PartitionComponents(Mesh);

		if (Components.empty())
		{
			Charts = PartitionGenus(Ctx, Mesh);
		}
		else
		{
			for (FMesh& Component : Components)
			{
				std::vector<FMesh> ComponentCharts = PartitionGenus(Ctx, Component);

				for (FMesh& Chart : ComponentCharts)
				{
					Charts.push_back(std::move(Chart));
				}
			}
		}
	}

	for (int32 c = 0; c < static_cast<int32>(Charts.size()); ++c)
	{
		const std::string Label = "pipeline: chart " + std::to_string(c) + " post-partition";
		ValidatePinches(Charts[c], Label.c_str());
	}

	if (Rec && Charts.size() >= 2)
	{
		for (size_t i = 0; i < Charts.size(); ++i)
		{
			const int32 ChartTopo = Rec->NewTopo(Charts[i].VRest, Charts[i].F);
			Rec->Emit(Events::Chart(static_cast<int32>(i), static_cast<int32>(Charts.size()), ChartTopo,
			                        Charts[i].NumVerts(), Charts[i].NumFaces()));
		}
	}

	if (Charts.size() <= 1)
	{
		if (!Charts.empty())
		{
			Mesh = std::move(Charts[0]);
		}

		FCutPipelineResult Out = RunChart(Ctx, Mesh, Params, 0, Rec);
		Out.ReduceSeconds = ReduceSeconds;

		return Out;
	}

	FCutPipelineResult Out;
	Out.ReduceSeconds = ReduceSeconds;
	int32 TotalSlits = 0;

	const int32 Root = AllocScope();
	if (Rec)
	{
		Rec->Emit(Events::Scope(Root, -1, 0, "partitions (" + std::to_string(Charts.size()) + ")"));
	}

	FDropDoneSink ChartFilter(Rec);
	FVizSink* ChartRec = Rec ? &ChartFilter : nullptr;

	std::vector<FCutPipelineResult> Results(Charts.size());
	const int32 NumWorkers = std::clamp(Ctx.Config.Run.MaxConcurrentCharts, 1, static_cast<int32>(Charts.size()));

	if (NumWorkers <= 1)
	{
		for (size_t i = 0; i < Charts.size(); ++i)
		{
			Results[i] = RunChartJob(Ctx, Charts, i, Params, Root, ChartRec);
		}
	}
	else
	{
		RunChartJobsParallel(Ctx, Charts, Params, Root, ChartRec, NumWorkers, Results);
	}

	MergeChartResults(Charts, Results, Out, TotalSlits);

	EmitFlatAtlas(Rec, Out.AtlasV, Out.AtlasRest, Out.AtlasF, Out.AtlasChart);

	JOULE_LOG(Display, Partition, "Done: %zu charts, %d slits total, %zu islands", Out.ChartMeshes.size(), TotalSlits, Out.Islands.size());

	if (Rec)
	{
		Rec->Emit(Events::HoistDone(TotalSlits, static_cast<int32>(Out.Islands.size())));
	}

	return Out;
}
