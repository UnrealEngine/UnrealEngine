// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULE/Optimizer.h"

#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Pipeline.h"
#include "JOULECore/Internal/JOULE/Projection/Projection.h"
#include "JOULECore/Internal/JOULE/Solve/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProjectNPP.h"
#include "JOULECore/Internal/JOULE/Viz/JouleVizCaptureSink.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldExport.h"
#include "JOULECore/Internal/JOULE/Voxel/JouleField.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Viz/JouleVizCapture.h"

#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <vector>

static constexpr int64 GBinElemBytes = 4;
static constexpr int64 GTransferBinArrays = 4;
static constexpr int64 GBytesPerMiB = 1024 * 1024;
static constexpr double GMsPerSecond = 1000.0;

struct FBakeChart
{
	/** The final chart mesh to bake (uses Mesh.V) */
	JOULE::FMesh* Mesh = nullptr;

	/** Atlas chart index the viz stream named this chart, or -1 when it was never registered */
	int32 Chart = -1;

	/** Topology id that atlas chart event was keyed on (meaningless when Chart < 0) */
	int32 Topo = -1;
};

static JOULE::FMesh ToInternalMesh(const JOULE::FJOULEMesh& In)
{
	JOULE::FMesh Mesh;

	const int32 NumVerts = In.Vertices.Num();
	const int32 NumTris = In.Indices.Num() / 3;

	Mesh.VRest.resize(NumVerts, 3);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Mesh.VRest.row(Vert) << In.Vertices[Vert].X, In.Vertices[Vert].Y, In.Vertices[Vert].Z;
	}

	Mesh.F.resize(NumTris, 3);
	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		Mesh.F.row(Tri) << In.Indices[3 * Tri], In.Indices[3 * Tri + 1], In.Indices[3 * Tri + 2];
	}

	Mesh.V = JOULE::MatX::Zero(NumVerts, 2);
	Mesh.Origin.resize(NumVerts);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Mesh.Origin(Vert) = Vert;
	}

	Mesh.ComputeFeatures();

	return Mesh;
}

static void NormalizeToUnit(JOULE::FJOULEMesh& Mesh, FVector3d& OutCenter, double& OutInvScale)
{
	OutCenter = FVector3d::ZeroVector;
	OutInvScale = 1.0;

	if (Mesh.Vertices.Num() == 0)
	{
		return;
	}

	FVector3d BoxMin = Mesh.Vertices[0];
	FVector3d BoxMax = BoxMin;
	for (const FVector3d& P : Mesh.Vertices)
	{
		BoxMin = FVector3d::Min(BoxMin, P);
		BoxMax = FVector3d::Max(BoxMax, P);
	}

	OutCenter = 0.5 * (BoxMin + BoxMax);
	const double MaxExtent = (BoxMax - BoxMin).GetMax();
	const double Scale = MaxExtent > 0.0 ? 2.0 / MaxExtent : 1.0;
	OutInvScale = 1.0 / Scale;

	for (FVector3d& P : Mesh.Vertices)
	{
		P = (P - OutCenter) * Scale;
	}
}

static void DenormalizeResult(JOULE::FJOULEResult& Result, const FVector3d& Center, double InvScale)
{
	for (FVector3d& P : Result.Transfer.Positions)
	{
		P = P * InvScale + Center;
	}

	for (FVector3d& P : Result.Source.Positions)
	{
		P = P * InvScale + Center;
	}

	Result.Field.PMin  = Result.Field.PMin * InvScale + Center;
	Result.Field.Scale = InvScale > 0.0 ? Result.Field.Scale / InvScale : Result.Field.Scale;
}

static void EmitTransferPart(const JOULE::FBuildContext& Ctx, JOULE::FVizSink* Rec, const char* Part,
                             const TArray<FVector3d>& Pos, const TArray<int32>& Idx, const TArray<FVector2f>& Uv,
                             const TArray<int32>& FaceChart, int32 NumSplit, int32 Injective,
                             const TArray<FVector3f>& PackXf = TArray<FVector3f>())
{
	const int32 NumVerts = Pos.Num();
	const int32 NumTris  = Idx.Num() / 3;

	if (NumVerts == 0 || NumTris == 0 || Uv.Num() != NumVerts)
	{
		JOULE_LOG(Display, Viz, "Transfer '%hs': nothing to stream (verts=%d tris=%d uvs=%d)", Part, NumVerts, NumTris, Uv.Num());
		return;
	}

	int32 MaxChart = 0;
	const bool bHaveChart = (FaceChart.Num() == NumTris);
	if (bHaveChart)
	{
		for (const int32 Chart : FaceChart)
		{
			MaxChart = FMath::Max(MaxChart, Chart);
		}
	}
	const bool bSendChart = bHaveChart && MaxChart > 0;

	const int64 Bytes = GBinElemBytes * GTransferBinArrays
		+ GBinElemBytes * 3 * NumTris
		+ (bSendChart ? GBinElemBytes * NumTris : 0)
		+ GBinElemBytes * 3 * NumVerts
		+ GBinElemBytes * 2 * NumVerts;

	const int64 CapMB = Ctx.Config.Run.VizTransferMaxMB;
	if (CapMB > 0 && Bytes > CapMB * GBytesPerMiB)
	{
		JOULE_LOG(Display, Viz, "Transfer '%hs': SKIPPED -- %.1f MiB exceeds VizTransferMaxMB=%lld (%d verts, %d tris)",
			Part, Bytes / static_cast<double>(GBytesPerMiB), static_cast<int64>(CapMB), NumVerts, NumTris);
		return;
	}

	std::vector<int> IdxOut(static_cast<size_t>(NumTris) * 3);
	for (int32 i = 0; i < 3 * NumTris; ++i)
	{
		IdxOut[i] = Idx[i];
	}

	std::vector<int> ChartOut;
	if (bSendChart)
	{
		ChartOut.resize(static_cast<size_t>(NumTris));
		for (int32 Tri = 0; Tri < NumTris; ++Tri)
		{
			ChartOut[Tri] = FaceChart[Tri];
		}
	}

	std::vector<float> PosOut(static_cast<size_t>(NumVerts) * 3);
	std::vector<float> UvOut(static_cast<size_t>(NumVerts) * 2);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		PosOut[3 * Vert] = static_cast<float>(Pos[Vert].X);
		PosOut[3 * Vert + 1] = static_cast<float>(Pos[Vert].Y);
		PosOut[3 * Vert + 2] = static_cast<float>(Pos[Vert].Z);
		UvOut[2 * Vert] = Uv[Vert].X;
		UvOut[2 * Vert + 1] = Uv[Vert].Y;
	}

	JOULE::Events::FTransferStats Stats;
	Stats.NumVerts = NumVerts;
	Stats.NumTris = NumTris;
	Stats.NumCharts = MaxChart + 1;
	Stats.NumSplit = NumSplit;
	Stats.Inj = Injective;
	Stats.Bin = Rec->NextBinId();
	if (Stats.Bin >= 0)
	{
		Rec->PutBin(Stats.Bin, JOULE::PackMeshBin({&IdxOut, &ChartOut}, {&PosOut, &UvOut}));
	}

	std::vector<float> XfOut;
	XfOut.reserve(3 * PackXf.Num());
	for (const FVector3f& Xf : PackXf)
	{
		XfOut.push_back(Xf.X);
		XfOut.push_back(Xf.Y);
		XfOut.push_back(Xf.Z);
	}

	Rec->Emit(JOULE::Events::Transfer(Part, Rec->NextTopoId(), Stats, XfOut));
	JOULE_LOG(Display, Viz, "Transfer '%hs': %d verts, %d tris, %d charts, %.1f MiB",
		Part, NumVerts, NumTris, Stats.NumCharts, Bytes / static_cast<double>(GBytesPerMiB));
}

static void FillSummary(const JOULE::FBuildContext& Ctx, const JOULE::FMesh& Mesh, JOULE::FCutPipelineResult& Res, JOULE::FJOULEResult& Result)
{
	const JOULE::FCutTrace& Trace = Res.Trace;
	Result.Summary.Joule.Reserve(static_cast<int32>(Trace.Joule.size()));
	for (double V : Trace.Joule)
	{
		Result.Summary.Joule.Add(V);
	}

	Result.Summary.NumSlits = static_cast<int32>(Trace.Slits.size());

	Result.Summary.Comps.Reserve(static_cast<int32>(Trace.Comps.size()));
	for (int32 Count : Trace.Comps)
	{
		Result.Summary.Comps.Add(Count);
	}

	Result.Summary.bInjective = Mesh.CheckInversion();
	Result.Summary.bManifold  = JOULE::IsManifoldBoundary(Mesh);

	for (JOULE::FMesh& Chart : Res.ChartMeshes)
	{
		Result.Summary.Charts.Add(JOULE::FJOULEResult::FChartStat{ Chart.NumVerts(), JOULE::Distortion(Ctx, Chart, Chart.V),
			JOULE::SD::Distortion(Chart, Chart.V), Chart.CheckInversion() });
	}
}

static std::vector<JOULE::FMesh*> FinalCharts(JOULE::FMesh& Mesh, JOULE::FCutPipelineResult& Res)
{
	std::vector<JOULE::FMesh*> Finals;
	if (Res.ChartMeshes.empty())
	{
		Finals.push_back(&Mesh);
	}
	else
	{
		for (JOULE::FMesh& Chart : Res.ChartMeshes)
		{
			Finals.push_back(&Chart);
		}
	}

	return Finals;
}

static std::vector<FBakeChart> BakeCharts(JOULE::FMesh& Main, JOULE::FCutPipelineResult& Res, const std::vector<JOULE::FMesh*>& Finals)
{
	std::vector<FBakeChart> Out;

	if (Res.AtlasCharts.empty())
	{
		for (JOULE::FMesh* Final : Finals)
		{
			Out.push_back(FBakeChart{Final, -1, -1});
		}

		return Out;
	}

	for (int32 Chart = 0; Chart < static_cast<int32>(Res.AtlasCharts.size()); ++Chart)
	{
		const JOULE::FAtlasChartRef& Ref = Res.AtlasCharts[Chart];
		if (Ref.Src >= static_cast<int32>(Res.Islands.size()))
		{
			JOULE_LOG(Warning, Proj, "Atlas chart %d names island %d of %zu -- skipping its projection bake",
				Chart, Ref.Src, Res.Islands.size());
			continue;
		}

		Out.push_back(FBakeChart{Ref.Src < 0 ? &Main : &Res.Islands[Ref.Src].Mesh, Chart, Ref.Topo});
	}

	return Out;
}

static void BakeProjections(const JOULE::FBuildContext& Ctx, JOULE::FVizSink* Rec, JOULE::FMesh& Mesh,
                            JOULE::FCutPipelineResult& Res, const std::vector<JOULE::FMesh*>& Finals)
{
	for (FBakeChart& Target : BakeCharts(Mesh, Res, Finals))
	{
		const JOULE::FProjectionAssets Assets = JOULE::BakeProjection(Ctx, *Target.Mesh);
		if (!Assets.bBaked)
		{
			continue;
		}

		JOULE_LOG(Display, Proj, "Chart %d: baked read-fit U' + %zu inline-sdf cell methods", Target.Chart,
			Assets.CellVf.size());

		if (Rec && Target.Chart >= 0)
		{
			const int32 Bin = Rec->NextBinId();
			if (Bin >= 0)
			{
				Rec->PutBin(Bin, JOULE::PackProjectionBin(Assets));
			}

			Rec->Emit(JOULE::Events::ProjAssets(Target.Chart, Target.Topo, Assets.Res, Assets.Scale, Assets.PMin,
			                                    static_cast<int32>(Assets.UPrime.rows()), Assets.CellPMin, Assets.CellScale,
			                                    Assets.CellNx, Assets.CellNy, Assets.CellNz, Bin));
		}
	}
}

static void EmitVizTransfer(const JOULE::FBuildContext& Ctx, JOULE::FVizSink* Rec, JOULE::FDeferDoneSink& DeferDone,
                            const JOULE::FJOULEMesh& InputMesh, const JOULE::FJOULEResult& Result)
{
	const int32 PreInjective  = Result.Validation.bValidated ? (Result.Validation.bPreInjective ? 1 : 0) : -1;
	const int32 PostInjective = Result.Validation.bValidated ? (Result.Validation.bPostInjective ? 1 : 0) : -1;

	EmitTransferPart(Ctx, Rec, "coarse", Result.Source.Positions, Result.Source.Indices, Result.Source.UVs,
		Result.Source.FaceChartIndices, /*NumSplit*/ -1, PreInjective);
	EmitTransferPart(Ctx, Rec, "fine", Result.Transfer.Positions, Result.Transfer.Indices, Result.Transfer.VertexUVs,
		Result.Transfer.FaceChartIndices, Result.Transfer.Positions.Num() - InputMesh.Vertices.Num(), PostInjective,
		Result.Transfer.ChartPackTransforms);

	Rec->Emit(DeferDone.HeldDone.empty()
		? JOULE::Events::Done(Result.Summary.NumSlits, Result.Summary.Joule.IsEmpty() ? 0.0 : Result.Summary.Joule.Last(),
			Result.Summary.TotalMs / GMsPerSecond)
		: std::move(DeferDone.HeldDone));
}

JOULE::FJOULEResult JOULE::JOULEOptimize(const FJOULEMesh& InputMesh, const FJOULEConfig& Config)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Optimize);
	FJOULEResult Result;

	const FBuildContext Ctx(Config);

	FJOULEMesh NormalizedMesh = InputMesh;
	FVector3d Center   = FVector3d::ZeroVector;
	double    InvScale = 1.0;
	NormalizeToUnit(NormalizedMesh, Center, InvScale);
	FMesh Mesh = ToInternalMesh(NormalizedMesh);

	TSharedPtr<FJouleVizCaptureSink> Sink;
	FVizSink* Rec = nullptr;
	if (Config.Run.bRecordViz)
	{
		Sink = MakeShared<FJouleVizCaptureSink>();
		Sink->Capture->Label = FString::Printf(TEXT("JOULE res=%d cuts=%d"), Config.Run.Res, Config.Run.MaxCuts);
		Sink->Capture->SourceMesh = InputMesh;
		FJouleVizHistory::Get().Add(Sink->Capture);
		Rec = Sink.Get();
	}

	// The pipeline's own done event is held back until the transfer has streamed
	FDeferDoneSink DeferDone(Rec);
	FVizSink* PipeRec = Rec ? &DeferDone : nullptr;

	const double TimeStart = FPlatformTime::Seconds();
	const FCutPipelineParams Params{Config.Run.Res, Config.Run.MaxCuts,
		Config.Run.GeomIter, Config.Run.ProbeIters, Config.Run.Thres, Config.Run.WScaf};
	FCutPipelineResult Res = RunCutPipeline(Ctx, Mesh, Params, PipeRec);
	const double TimePipeline = FPlatformTime::Seconds();

	FillSummary(Ctx, Mesh, Res, Result);
	const std::vector<FMesh*> Finals = FinalCharts(Mesh, Res);

	BakeProjections(Ctx, Rec, Mesh, Res, Finals);
	const double TimeProjection = FPlatformTime::Seconds();

	BackProjectNPP(Ctx, NormalizedMesh, Mesh, Res, Finals, Result, Config.Run.bValidateTransfer, Center, InvScale);
	const double TimeTransfer = FPlatformTime::Seconds();

	ExportResultField(Ctx, Mesh, Res, Finals, InvScale, Result);
	const double TimeFieldExport = FPlatformTime::Seconds();

	Result.Summary.ReduceMs      = Res.ReduceSeconds * GMsPerSecond;
	Result.Summary.SolveMs       = (TimePipeline - TimeStart) * GMsPerSecond - Result.Summary.ReduceMs;
	Result.Summary.ProjectionMs  = (TimeProjection - TimePipeline) * GMsPerSecond;
	Result.Summary.TransferMs    = (TimeTransfer - TimeProjection) * GMsPerSecond;
	Result.Summary.FieldExportMs = (TimeFieldExport - TimeTransfer) * GMsPerSecond;
	Result.Summary.TotalMs       = (TimeFieldExport - TimeStart) * GMsPerSecond;

	JOULE_LOG(Display, Time, "Build %.2fs [reduce %.2fs, rec-solve %.2fs, projection %.2fs, transfer %.2fs, field-export %.2fs]",
		Result.Summary.TotalMs / GMsPerSecond, Result.Summary.ReduceMs / GMsPerSecond, Result.Summary.SolveMs / GMsPerSecond,
		Result.Summary.ProjectionMs / GMsPerSecond, Result.Summary.TransferMs / GMsPerSecond, Result.Summary.FieldExportMs / GMsPerSecond);

	if (Rec)
	{
		EmitVizTransfer(Ctx, Rec, DeferDone, InputMesh, Result);
	}

	DenormalizeResult(Result, Center, InvScale);

	return Result;
}
