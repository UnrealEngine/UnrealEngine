// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULE/Optimizer.h"

#include "JOULECore/Internal/JOULE/Core/Cancel.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Export/FieldExport.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Pipeline/Pipeline.h"
#include "JOULECore/Internal/JOULE/Core/RunFrame.h"
#include "JOULECore/Internal/JOULE/Pipeline/VizTransfer.h"
#include "JOULECore/Internal/JOULE/Projection/Projection.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject.h"
#include "JOULECore/Internal/JOULE/Transfer/VolumetricTransfer.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Viz/JouleVizCapture.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/SharedPointer.h"

#include <atomic>
#include <utility>

static bool GJouleDumpInput = false;
static FAutoConsoleVariableRef CVarJouleDumpInput(
	TEXT("JOULE.DumpInput"),
	GJouleDumpInput,
	TEXT("Dump every optimize input to Saved/JOULE/Input as .obj + .cfg"));

static void DumpInput(const JOULE::FJOULEMesh& InputMesh, const FJOULEConfig& Config)
{
	static std::atomic<int32> GDumpSequence{ 0 };

	const FString Stem = FPaths::Combine(
		FPaths::ProjectSavedDir(),
		TEXT("JOULE"),
		TEXT("Input"),
		FString::Printf(TEXT("JOULE_%s_%d_%dv"), *FDateTime::Now().ToString(), GDumpSequence++, InputMesh.Vertices.Num()));

	// Positions at full double precision so the replay is exact
	FString Obj;
	for (const FVector3d& P : InputMesh.Vertices)
	{
		Obj.Appendf(TEXT("v %.17g %.17g %.17g\n"), P.X, P.Y, P.Z);
	}

	for (int32 i = 0; i + 2 < InputMesh.Indices.Num(); i += 3)
	{
		Obj.Appendf(TEXT("f %d %d %d\n"), InputMesh.Indices[i] + 1, InputMesh.Indices[i + 1] + 1, InputMesh.Indices[i + 2] + 1);
	}

	const bool bObj = FFileHelper::SaveStringToFile(Obj, *(Stem + TEXT(".obj")));
	const bool bCfg = FFileHelper::SaveStringToFile(JOULE::ConfigToText(Config), *(Stem + TEXT(".cfg")));
	if (bObj && bCfg)
	{
		JOULE_LOG(Display, Dump, "Input dumped to %ls.obj/.cfg", *Stem);
	}

	else
	{
		JOULE_LOG(Warning, Dump, "Failed to dump input to %ls", *Stem);
	}
}

JOULE::FJOULEOutcome JOULE::JOULEOptimize(const FJOULEMesh& InputMesh, const FJOULEConfig& Config, FVizSink* Viz, const FJOULECancel* Cancel)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Optimize);

	FJOULEOutcome Outcome;

	if (GJouleDumpInput)
	{
		DumpInput(InputMesh, Config);
	}

	if (InputMesh.Vertices.Num() == 0 || InputMesh.Indices.Num() < 3)
	{
		Outcome.Status = EOptimizeStatus::EmptyInput;
		Outcome.Error = TEXT("optimize: empty input mesh");
		return Outcome;
	}

	const FBuildContext Ctx(Config, Cancel);
	const double TimeStart = FPlatformTime::Seconds();

	FJOULEMesh NormalizedMesh = InputMesh;
	const FRunFrame Frame = FRunFrame::Normalize(NormalizedMesh);

	// Degenerate input triangles are left to the reduce, whose repair conditions them away
	FChart Chart;
	if (ToInternalMesh(NormalizedMesh, Chart.Mesh) != EMeshFeatures::Ok)
	{
		JOULE_LOG(Display, Optimize, "Degenerate rest triangle(s) in the input -> left to the reduce repair");
	}

	// A recording the caller did not provide a sink for is made here and handed back with the outcome
	TSharedPtr<FVizSink> OwnSink;
	FVizSink* Rec = Viz;
	if (!Rec && Config.Run.bRecordViz)
	{
		TSharedRef<FJouleVizCapture> Capture = MakeShared<FJouleVizCapture>();
		Capture->Label = FString::Printf(TEXT("JOULE res=%d cuts=%d"), Config.Run.Res, Config.Run.MaxCuts);
		Capture->SourceMesh = InputMesh;
		OwnSink = MakeCaptureSink(Capture);
		Outcome.Capture = Capture;
		Rec = OwnSink.Get();
	}

	// The pipeline's own done event is held back until the transfer has streamed
	FDeferDoneSink DeferDone(Rec);
	FVizSink* PipeRec = Rec ? &DeferDone : nullptr;

	FCutPipelineParams Params;
	Params.Res = Config.Run.Res;
	Params.MaxCuts = Config.Run.MaxCuts;
	Params.GeomIter = Config.Run.GeomIter;
	Params.ProbeIters = Config.Run.ProbeIters;
	Params.Thres = Config.Run.Thres;
	Params.WScaf = Config.Run.WScaf;

	FChartOutcome Pipe = RunCutPipeline(Ctx, std::move(Chart), Params, PipeRec);
	const double TimePipeline = FPlatformTime::Seconds();

	// DegenerateInput is the entry's own verdict on the input; anything the stages report is a stage failure naming its stage
	switch (Pipe.Status)
	{
	case EStageStatus::Ok:
		break;
	case EStageStatus::Cancelled:
		Outcome.Status = EOptimizeStatus::Cancelled;
		Outcome.Error = Pipe.Error;
		return Outcome;
	default:
		Outcome.Status = EOptimizeStatus::StageFailed;
		Outcome.Error = Pipe.Error;
		return Outcome;
	}

	FJOULEResult& Result = Outcome.Result;
	FillSummary(Ctx, Pipe.Set, Result);

	if (CancelRequested(Ctx))
	{
		Outcome.Status = EOptimizeStatus::Cancelled;
		Outcome.Error = TEXT("cancelled: before projection");
		return Outcome;
	}

	BakeProjections(Ctx, Pipe.Set, Rec);
	const double TimeProjection = FPlatformTime::Seconds();

	if (CancelRequested(Ctx))
	{
		Outcome.Status = EOptimizeStatus::Cancelled;
		Outcome.Error = TEXT("cancelled: before transfer");
		return Outcome;
	}

	switch (Ctx.Config.Run.TransferMode)
	{
	case EJOULETransferMode::VolumetricApproximate:
		VolumetricTransfer(Ctx, NormalizedMesh, Pipe.Set, Result, Frame);
		break;
	default:
		BackProject(Ctx, NormalizedMesh, Pipe.Set, Result, Frame);
		break;
	}

	const double TimeTransfer = FPlatformTime::Seconds();

	if (CancelRequested(Ctx))
	{
		Outcome.Status = EOptimizeStatus::Cancelled;
		Outcome.Error = TEXT("cancelled: before export");
		return Outcome;
	}

	ExportResultField(Ctx, Pipe.Set, Frame, Result);
	const double TimeFieldExport = FPlatformTime::Seconds();

	static constexpr double GMsPerSecond = 1000.0;
	Result.Summary.ReduceMs      = Pipe.Set.ReduceSeconds * GMsPerSecond;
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

	Frame.Denormalize(Result);

	return Outcome;
}
