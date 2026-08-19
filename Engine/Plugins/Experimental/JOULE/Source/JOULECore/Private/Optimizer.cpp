// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULE/Optimizer.h"

#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Core/Obj.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Pipeline.h"
#include "JOULECore/Internal/JOULE/Projection/Projection.h"
#include "JOULECore/Internal/JOULE/Solve/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject.h"
#include "JOULECore/Internal/JOULE/Viz/JouleVizCaptureSink.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULECore/Internal/JOULE/Voxel/JouleField.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Viz/JouleVizCapture.h"

#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <string>
#include <vector>

static constexpr int64 GBinElemBytes = 4;
static constexpr int64 GTransferBinArrays = 4;
static constexpr int64 GBytesPerMiB = 1024 * 1024;
static constexpr double GMsPerSecond = 1000.0;

static JOULE::FMesh ToInternalMesh(const JOULE::FJOULEMesh& In)
{
	JOULE::FMesh M;

	const int NV = In.Vertices.Num();
	const int NT = In.Indices.Num() / 3;

	M.VRest.resize(NV, 3);

	for (int i = 0; i < NV; ++i)
	{
		M.VRest.row(i) << In.Vertices[i].X, In.Vertices[i].Y, In.Vertices[i].Z;
	}

	M.F.resize(NT, 3);

	for (int t = 0; t < NT; ++t)
	{
		M.F.row(t) << In.Indices[3 * t], In.Indices[3 * t + 1], In.Indices[3 * t + 2];
	}

	M.V = JOULE::MatX::Zero(NV, 2);
	M.Origin.resize(NV);

	for (int i = 0; i < NV; ++i)
	{
		M.Origin(i) = i;
	}

	M.ComputeFeatures();

	return M;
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

static void DenormalizeResult(JOULE::FJOULEResult& R, const FVector3d& Center, double InvScale)
{
	for (FVector3d& P : R.Transfer.Positions)
	{
		P = P * InvScale + Center;
	}

	for (FVector3d& P : R.Source.Positions)
	{
		P = P * InvScale + Center;
	}

	for (JOULE::FJOULEField& F : R.Fields)
	{
		F.PMin  = F.PMin * InvScale + Center;
		F.Scale = InvScale > 0.0 ? F.Scale / InvScale : F.Scale;
	}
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
		for (const int32 C : FaceChart)
		{
			MaxChart = FMath::Max(MaxChart, C);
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

		for (int32 t = 0; t < NumTris; ++t)
		{
			ChartOut[t] = FaceChart[t];
		}
	}

	std::vector<float> PosOut(static_cast<size_t>(NumVerts) * 3);
	std::vector<float> UvOut(static_cast<size_t>(NumVerts) * 2);

	for (int32 v = 0; v < NumVerts; ++v)
	{
		PosOut[3 * v] = static_cast<float>(Pos[v].X);
		PosOut[3 * v + 1] = static_cast<float>(Pos[v].Y);
		PosOut[3 * v + 2] = static_cast<float>(Pos[v].Z);
		UvOut[2 * v] = Uv[v].X;
		UvOut[2 * v + 1] = Uv[v].Y;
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

static JOULE::FJOULEField ExportField(JOULE::FMesh& Mesh)
{
	JOULE::FJOULEField Out;

	const JOULE::MatX USlot = JOULE::FieldCornerUvSlots(Mesh, Mesh.V);

	const JOULE::FJouleCache& Cache = JOULE::GetCache(Mesh);
	const JOULE::VecXi& LeafDepth   = Cache.Coupling.LeafDepth;
	const JOULE::MatXi& LeafI       = Cache.Coupling.LeafI;
	const JOULE::MatXi& LeafCorner  = Cache.Viz.LeafCorner;

	const int32 LeafCount = static_cast<int32>(LeafDepth.size());
	if (LeafCount == 0 || LeafI.rows() != LeafCount || LeafCorner.rows() != LeafCount || USlot.rows() == 0)
	{
		return Out;
	}

	Out.PMin  = FVector3d(Cache.Coupling.PMin.x(), Cache.Coupling.PMin.y(), Cache.Coupling.PMin.z());
	Out.Scale = Cache.Coupling.Scale;
	Out.Res   = Cache.Res;

	Out.CornerUVs.SetNumUninitialized(static_cast<int32>(USlot.rows()));
	for (int32 Slot = 0; Slot < Out.CornerUVs.Num(); ++Slot)
	{
		Out.CornerUVs[Slot] = FVector2f(static_cast<float>(USlot(Slot, 0)), static_cast<float>(USlot(Slot, 1)));
	}

	Out.Leaves.SetNum(LeafCount);
	for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
	{
		JOULE::FJOULEFieldLeaf& L = Out.Leaves[Leaf];
		L.Depth = LeafDepth(Leaf);

		for (int32 k = 0; k < 3; ++k)
		{
			L.Cell[k] = LeafI(Leaf, k);
		}

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			L.Corners[Corner] = LeafCorner(Leaf, Corner);
		}
	}

	Out.Leaves.Sort([](const JOULE::FJOULEFieldLeaf& A, const JOULE::FJOULEFieldLeaf& B)
	{
		return JOULE::FJOULEField::CellKey(A.Depth, A.Cell) < JOULE::FJOULEField::CellKey(B.Depth, B.Cell);
	});

	return Out;
}

struct FBakeChart
{
	/** The final chart mesh to bake (uses Mesh.V) */
	JOULE::FMesh* Mesh = nullptr;

	/** Atlas chart index the viz stream named this chart, or -1 when it was never registered */
	int32 Chart = -1;

	/** Topology id that atlas chart event was keyed on (meaningless when Chart < 0) */
	int32 Topo = -1;
};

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

JOULE::FJOULEResult JOULE::JOULEOptimize(const FJOULEMesh& InputMesh, const FJOULEConfig& Config)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Optimize);
	FJOULEResult R;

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

	FDeferDoneSink DeferDone(Rec);
	FVizSink* PipeRec = Rec ? &DeferDone : nullptr;

	const double T0 = FPlatformTime::Seconds();
	const FCutPipelineParams Params{Config.Run.Res, Config.Run.MaxCuts,
		Config.Run.GeomIter, Config.Run.ProbeIters, Config.Run.Thres, Config.Run.WScaf};

	FCutPipelineResult Res = RunCutPipeline(Ctx, Mesh, Params, PipeRec);

	const double T1 = FPlatformTime::Seconds();

	const FCutTrace& Trace = Res.Trace;
	R.Summary.Joule.Reserve(static_cast<int32>(Trace.Joule.size()));
	for (double V : Trace.Joule)
	{
		R.Summary.Joule.Add(V);
	}

	R.Summary.NumSlits = static_cast<int32>(Trace.Slits.size());

	R.Summary.Comps.Reserve(static_cast<int32>(Trace.Comps.size()));
	for (int C : Trace.Comps)
	{
		R.Summary.Comps.Add(C);
	}

	R.Summary.bInjective = Mesh.CheckInversion();
	R.Summary.bManifold  = IsManifoldBoundary(Mesh);

	for (FMesh& Cm : Res.ChartMeshes)
	{
		R.Summary.Charts.Add(FJOULEResult::FChartStat{ Cm.NumVerts(), Distortion(Ctx, Cm, Cm.V),
			SD::Distortion(Cm, Cm.V), Cm.CheckInversion() });
	}

	std::vector<FMesh*> Finals;

	if (Res.ChartMeshes.empty())
	{
		Finals.push_back(&Mesh);
	}
	else
	{
		for (FMesh& Cm : Res.ChartMeshes)
		{
			Finals.push_back(&Cm);
		}
	}

	for (FBakeChart& Target : BakeCharts(Mesh, Res, Finals))
	{
		const FProjectionAssets Pa = BakeProjection(Ctx, *Target.Mesh);
		if (!Pa.bBaked)
		{
			continue;
		}

		JOULE_LOG(Display, Proj, "Chart %d: baked read-fit U' + %zu inline-sdf cell methods", Target.Chart,
			Pa.CellVf.size());

		if (Rec && Target.Chart >= 0)
		{
			const int32 PBin = Rec->NextBinId();
			if (PBin >= 0)
			{
				Rec->PutBin(PBin, PackProjectionBin(Pa));
			}

			Rec->Emit(Events::ProjAssets(Target.Chart, Target.Topo, Pa.Res, Pa.Scale, Pa.PMin,
			                                    static_cast<int32>(Pa.UPrime.rows()), Pa.CellPMin, Pa.CellScale,
			                                    Pa.CellNx, Pa.CellNy, Pa.CellNz, PBin));
		}
	}

	const double T2 = FPlatformTime::Seconds();

	BackTransfer(Ctx, NormalizedMesh, Mesh, Res, R, Config.Run.bValidateTransfer);
	const double T3 = FPlatformTime::Seconds();

	R.Fields.Reserve(static_cast<int32>(Finals.size()));
	for (FMesh* Final : Finals)
	{
		R.Fields.Add(ExportField(*Final));
	}

	R.Summary.CutMs        = (T1 - T0) * GMsPerSecond;
	R.Summary.ProjectionMs = (T2 - T1) * GMsPerSecond;
	R.Summary.TransferMs   = (T3 - T2) * GMsPerSecond;
	R.Summary.TotalMs      = (T3 - T0) * GMsPerSecond;

	JOULE_LOG(Display, Time, "Build %.2fs [cut %.2fs, projection %.2fs, transfer %.2fs]",
		R.Summary.TotalMs / GMsPerSecond, R.Summary.CutMs / GMsPerSecond, R.Summary.ProjectionMs / GMsPerSecond,
		R.Summary.TransferMs / GMsPerSecond);

	for (int32 Ci = 0; Ci < R.Fields.Num(); ++Ci)
	{
		JOULE_LOG(Display, Field, "Chart %d field: %d leaves, %d corner values", Ci, R.Fields[Ci].Leaves.Num(),
			R.Fields[Ci].CornerUVs.Num());
	}

	if (Rec)
	{
		const int32 Inj    = R.Validation.bValidated ? (R.Validation.bPreInjective ? 1 : 0) : -1;
		const int32 InjOut = R.Validation.bValidated ? (R.Validation.bPostInjective ? 1 : 0) : -1;

		EmitTransferPart(Ctx, Rec, "coarse", R.Source.Positions, R.Source.Indices, R.Source.UVs,
			TArray<int32>(), /*NumSplit*/ -1, Inj);
		EmitTransferPart(Ctx, Rec, "fine", R.Transfer.Positions, R.Transfer.Indices, R.Transfer.VertexUVs,
			R.Transfer.FaceChartIndices, R.Transfer.Positions.Num() - InputMesh.Vertices.Num(), InjOut,
			R.Transfer.ChartPackTransforms);

		Rec->Emit(DeferDone.HeldDone.empty()
			? Events::Done(R.Summary.NumSlits, R.Summary.Joule.IsEmpty() ? 0.0 : R.Summary.Joule.Last(),
				R.Summary.TotalMs / GMsPerSecond)
			: std::move(DeferDone.HeldDone));
	}

	DenormalizeResult(R, Center, InvScale);

	return R;
}
