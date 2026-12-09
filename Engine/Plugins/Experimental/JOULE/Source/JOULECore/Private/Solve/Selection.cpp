// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Solve/Selection.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/Cancel.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Candidates.h"
#include "JOULECore/Internal/JOULE/Cuts/ChartCut.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Field/Blend.h"
#include "JOULECore/Internal/JOULE/Field/JouleField.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Solve/CommitGate.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlock.h"
#include "JOULECore/Internal/JOULE/Topology/Area.h"
#include "JOULECore/Internal/JOULE/Topology/OOB.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "JOULECore/Internal/JOULE/Topology/Tutte.h"
#include "JOULE/Core/JouleConfig.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

static constexpr double GSolveTol = 1e-8;
static constexpr int32 GCommitSolveIters = 200;
static constexpr double GHotResidualLow  = 3.0;
static constexpr double GHotResidualHigh = 5.0;
static constexpr bool GRecordCandidateIters = false;

static void ColdReinit(JOULE::FMesh& Mesh)
{
	// A chart with holes keeps its solved map: a fan-filled embedding starts it far from any good one
	if (JOULE::BoundaryLoops(Mesh).size() > 1)
	{
		return;
	}

	if (JOULE::InitTutte(Mesh) == JOULE::EInitTutte::SolveFailed)
	{
		JOULE_LOG(Display, ColdCut, "InitTutte failed -> warm start kept");
	}
}

struct FUvUpdate
{
	int32 Vert = -1;
	JOULE::Vec2  Uv = JOULE::Vec2::Zero();
};

static bool UntangleFlips(JOULE::FMesh& Mesh, int32 Iters)
{
	for (int32 Iteration = 0; Iteration < Iters; ++Iteration)
	{
		std::set<int32> BadVerts;
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			if (SignedUvArea(Mesh, Tri) < 0)
			{
				for (int32 k = 0; k < 3; ++k)
				{
					const int32 Vert = Mesh.F(Tri, k);
					if (!Mesh.BoundaryVert[Vert])
					{
						BadVerts.insert(Vert);
					}
				}
			}
		}

		if (BadVerts.empty())
		{
			return true;
		}
		
		JOULE_LOG(Display, Selection, "Untangled %u", static_cast<uint32>(BadVerts.size()));

		std::vector<FUvUpdate> Updates;
		Updates.reserve(BadVerts.size());
		for (int32 Vert : BadVerts)
		{
			JOULE::Vec2 Average = JOULE::Vec2::Zero();
			int32 NeighborCount = 0;
			for (int32 Neighbor : Mesh.VNeighbor[Vert])
			{
				Average += JOULE::Vec2(Mesh.V.row(Neighbor));
				++NeighborCount;
			}

			if (NeighborCount > 0)
			{
				Updates.push_back({Vert, Average / NeighborCount});
			}
		}

		for (const FUvUpdate& Update : Updates)
		{
			Mesh.V.row(Update.Vert) = Update.Uv;
		}
	}

	return Mesh.CheckInversion();
}

static double PackWeight(const JOULE::FBuildContext& Ctx, const JOULE::FSolveMode& Mode)
{
	return Mode.PackOverride >= 0.0 ? Mode.PackOverride : Ctx.Config.Cuts.PackW;
}

static std::string SeamJson(const JOULE::FMesh& Mesh)
{
	std::vector<float> Segments;
	for (const JOULE::FUEdge& Edge : JOULE::SeamEdgesOf(Mesh))
	{
		Segments.push_back(static_cast<float>(Mesh.V(Edge.U, 0)));
		Segments.push_back(static_cast<float>(Mesh.V(Edge.U, 1)));
		Segments.push_back(static_cast<float>(Mesh.V(Edge.V, 0)));
		Segments.push_back(static_cast<float>(Mesh.V(Edge.V, 1)));
	}

	return JOULE::FlatJson(Segments);
}

static std::vector<float> ResidualF32(const JOULE::VecX& Residual)
{
	std::vector<float> Out(Residual.size());
	for (int32 i = 0; i < Residual.size(); ++i)
	{
		Out[i] = static_cast<float>(Residual(i));
	}

	return Out;
}

static void SdCombF32(const JOULE::FMesh& Mesh, const JOULE::VecX& Residual, double KBlend,
                      std::vector<float>& OutSdpe, std::vector<float>& OutComb)
{
	const JOULE::VecX SdPerFace = JOULE::SD::EnergyPerElem(Mesh, Mesh.V);
	OutSdpe.resize(SdPerFace.size());
	OutComb.resize(SdPerFace.size());

	for (int32 i = 0; i < static_cast<int32>(SdPerFace.size()); ++i)
	{
		const double SdVal = SdPerFace(i);
		OutSdpe[i] = static_cast<float>(SdVal);

		const double VolDim = (i < static_cast<int32>(Residual.size())) ? Residual(i) : 0.0;
		const double SdExcess = SdVal > JOULE::SD::SDIsometry ? (SdVal - JOULE::SD::SDIsometry) / JOULE::SD::SDIsometry : 0.0;
		OutComb[i] = static_cast<float>((1.0 - KBlend) * VolDim + KBlend * SdExcess);
	}
}

struct FProbeScore
{
	double Blend = std::numeric_limits<double>::infinity();
	double Pack  = 0.0;

	/** This candidate splits the mesh into more than one chart */
	bool bSevered = false;

	/** The solved (probe-relaxed) sub-charts when severed, for commit-inherit */
	std::vector<JOULE::FChart> Charts;
};

struct FSlitProbe
{
	/** The trial chart: the cache deep-copied with its fit reset, the carried tree kept, the skeleton shared */
	JOULE::FChart Trial;
	JOULE::FBlobSink Buffer;
	JOULE::FVizSink* Rec = nullptr;
	JOULE::FSlit Slit;
	int32 Step = -1;
	int32 CandIndex = -1;

	/** Score BREAKDOWN (JOULE term, SD term, packing frac), so the viewer can show WHY a cand lost */
	double CandJoule = std::nan("");
	double CandSd    = std::nan("");
	double CandPack  = std::nan("");

	/** Cut-path viz of this probe's RegionSlitCut (moved off the cut result on success) */
	JOULE::FCutVizData CutViz;

	/** The build this probe runs under. Probes run on worker threads and only ever READ it. */
	const JOULE::FBuildContext& Ctx;

	FSlitProbe(const JOULE::FBuildContext& InCtx, const JOULE::FChart& Chart, JOULE::FVizSink* InRec, JOULE::FSlit InSlit,
	           int32 InStep, int32 InCandIndex)
		: Trial(Chart.CopyWithCache())
		, Buffer(InRec)
		, Rec(InRec)
		, Slit(InSlit)
		, Step(InStep)
		, CandIndex(InCandIndex)
		, Ctx(InCtx)
	{
	}

	void BufferSnapshot()
	{
		if (!Rec)
		{
			return;
		}

		const int32 Topo = Buffer.NewTopo(Trial.Mesh.VRest, Trial.Mesh.F);
		JOULE::EmitFieldConn(&Buffer, Topo, Ctx, Trial);

		const JOULE::VecX Residual = JOULE::JouleResidualPerElem(Ctx, Trial, Trial.Mesh.V);
		std::vector<float> Vpe = ResidualF32(Residual);
		const int32 Bin = Buffer.NextBinId();

		std::vector<float> Uv = JOULE::MatToF32(Trial.Mesh.V);
		std::vector<float> U = JOULE::MatToF32(JOULE::FieldCornerUvSlots(Ctx, Trial, Trial.Mesh.V));

		std::vector<float> Sdpe;
		std::vector<float> Comb;
		SdCombF32(Trial.Mesh, Residual, Ctx.Config.Blend.SDBlend, Sdpe, Comb);

		Buffer.PutBin(Bin, JOULE::PackFrameBin({&Uv, &Vpe, &U, nullptr, &Sdpe, &Comb}));
		Buffer.Emit(JOULE::Events::IterSnapshot("probe", Step, CandIndex, Topo, Bin, Ctx.Config.Blend.SDBlend));
	}

	void EmitCandidate(double Score, bool bValid, const char* Reason)
	{
		if (!Rec)
		{
			return;
		}

		JOULE::Events::FCandidateStats Stats;
		Stats.Step = Step;
		Stats.Index = CandIndex;
		Stats.Seed = Slit.SeedVert;
		Stats.bValid = bValid;
		Stats.Reason = Reason;
		Stats.Score = Score;
		Stats.Joule = CandJoule;
		Stats.Sd = CandSd;
		Stats.Pack = CandPack;

		const std::string BlobKey = std::to_string(Rec->NextSeq());
		const std::string Seam = SeamJson(Trial.Mesh);
		Stats.SeamJson = &Seam;
		Stats.BlobKey = &BlobKey;

		Rec->Emit(JOULE::Events::Candidate(Stats));
		Rec->PutBlob(BlobKey, Buffer.Json());
	}

	void BufferCutPath()
	{
		if (!Rec)
		{
			return;
		}

		Buffer.Emit(JOULE::Events::CutPath(Step, CandIndex, CutViz.Growth, CutViz.Connector, CutViz.Faces, CutViz.Membrane));
	}
};

struct FAdoptState
{
	/** The probed trial, adopted wholesale when it wins */
	JOULE::FChart Chart;

	/** The probe's air mesh */
	std::optional<JOULE::FMesh> Air;

	/** The probe scored and left a chart to adopt */
	bool bFilled = false;
};

// The chart's components as charts of their own; false when a piece has a degenerate rest triangle
static bool SplitChart(const JOULE::FChart& Chart, std::vector<JOULE::FChart>& OutCharts)
{
	return JOULE::DeriveComponents(Chart, OutCharts) == JOULE::EMeshFeatures::Ok;
}

static std::optional<FProbeScore> ScoreSlit(const JOULE::FBuildContext& Ctx, const JOULE::FChart& Chart, JOULE::FSlit Cand,
                                            int32 ProbeIters, double WScaf,
                                            const JOULE::FSolveMode& Mode, JOULE::FVizSink* Rec = nullptr, int32 Step = -1,
                                            int32 CandIndex = -1, JOULE::MatX* OutV = nullptr,
                                            FAdoptState* OutAdopt = nullptr)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Probe);

	const JOULE::FMesh& Mesh = Chart.Mesh;
	FSlitProbe Probe(Ctx, Chart, Rec, Cand, Step, CandIndex);
	JOULE::FChart& Trial = Probe.Trial;
	JOULE::FMesh& TrialMesh = Trial.Mesh;

	constexpr double Infinity = std::numeric_limits<double>::infinity();
	JOULE::FChartCutResult Cut = JOULE::RegionSlitCut(Ctx, Trial, Cand);
	if (Cut.AddCount == 0)
	{
		JOULE_LOG(Display, Solve, "[cand %d] no cut: %hs", CandIndex, Cut.Reject.c_str());
		Probe.BufferSnapshot();
		Probe.EmitCandidate(Infinity, false, ("no cut: " + Cut.Reject).c_str());
		return std::nullopt;
	}

	Probe.CutViz = std::move(Cut.Viz);
	Probe.BufferCutPath();

	// A flip cleanup moves uv only; the field cache stays valid
	if (!TrialMesh.CheckInversion())
	{
		const int32 CleanupIters = Ctx.Config.Cuts.FlipCleanup;
		if (!(CleanupIters > 0 && UntangleFlips(TrialMesh, CleanupIters)))
		{
			Probe.BufferSnapshot();
			Probe.EmitCandidate(Infinity, false, "cut flipped a triangle");
			return std::nullopt;
		}
	}

	if (JOULE::NumComponents(TrialMesh) != 1)
	{
		if (!Ctx.Config.Sever.bAllow)
		{
			Probe.BufferSnapshot();
			Probe.EmitCandidate(Infinity, false, "split into >1 chart");
			return std::nullopt;
		}

		std::vector<JOULE::FChart> Subs;
		if (!SplitChart(Trial, Subs))
		{
			Probe.BufferSnapshot();
			Probe.EmitCandidate(Infinity, false, "sever: degenerate sub-chart");
			return std::nullopt;
		}

		for (const JOULE::FChart& Sub : Subs)
		{
			if (!JOULE::IsPlanarChart(Sub.Mesh))
			{
				Probe.BufferSnapshot();
				Probe.EmitCandidate(Infinity, false, "sever: sub-chart not a disk");
				return std::nullopt;
			}
		}

		const double BoundaryBefore = RestBoundaryLen(Mesh);
		const double Diag = RestBboxDiag(Mesh);

		double AreaSum       = 0.0;
		double AreaDistSum   = 0.0;
		double BoundaryAfter = 0.0;
		const int32 SubCount = static_cast<int32>(Subs.size());
		for (int32 k = 0; k < SubCount; ++k)
		{
			JOULE::FChart& Sub = Subs[k];

			// Cold-open each piece (its own disk)
			ColdReinit(Sub.Mesh);

			JOULE::BijectiveSolveVSymBlock(Ctx, Sub, WScaf, ProbeIters, GSolveTol, false, false);
			if (!Sub.Mesh.CheckInversion())
			{
				Probe.BufferSnapshot();
				Probe.EmitCandidate(Infinity, false, "sever: sub probe flipped");
				return std::nullopt;
			}

			const double Area = RestArea(Sub.Mesh);
			const double Dist = JOULE::BlendDistortion(Ctx, Sub, Sub.Mesh.V);
			AreaSum += Area;
			AreaDistSum += Area * Dist;
			BoundaryAfter += RestBoundaryLen(Sub.Mesh);
		}

		const double Base = (AreaSum > 0.0) ? AreaDistSum / AreaSum : Infinity;
		const double Penalty = Ctx.Config.Sever.Penalty * std::max(0.0, BoundaryAfter - BoundaryBefore) / Diag;
		const double Score = Base + Penalty;
		JOULE_LOG(Display, Sever, "%d charts base=%g +seam-pen=%g -> %g", static_cast<int32>(Subs.size()), Base, Penalty, Score);

		Probe.BufferSnapshot();
		Probe.EmitCandidate(Score, true, "sever-scored");

		FProbeScore Result;
		Result.Blend = Score;
		Result.bSevered = true;
		Result.Charts = std::move(Subs);
		return Result;
	}

	if (!JOULE::IsManifoldBoundary(TrialMesh))
	{
		Probe.BufferSnapshot();
		Probe.EmitCandidate(Infinity, false, "non-manifold (crossing seam)");
		return std::nullopt;
	}

	if (!JOULE::IsPlanarChart(TrialMesh) || BoundaryLoops(TrialMesh).size() > BoundaryLoops(Mesh).size())
	{
		Probe.BufferSnapshot();
		Probe.EmitCandidate(Infinity, false, "non-disk (interior loop)");
		return std::nullopt;
	}

	ColdReinit(TrialMesh);

	JOULE::FVizSink* ProbeSink = (Rec && GRecordCandidateIters) ? &Probe.Buffer : nullptr;

	const std::optional<JOULE::FMesh> ProbeAir = JOULE::BijectiveSolveVSymBlock(
		Ctx, Trial, WScaf, ProbeIters, GSolveTol, false, true,
		ProbeSink, "probe", Step, CandIndex
	);

	if (!GRecordCandidateIters)
	{
		Probe.BufferSnapshot();
	}

	if (!TrialMesh.CheckInversion())
	{
		Probe.EmitCandidate(Infinity, false, "probe flipped");
		return std::nullopt;
	}

	// (1-K)*JOULE + K*SD.
	const double Score = JOULE::BlendDistortion(Ctx, Trial, TrialMesh.V);

	FProbeScore Result;
	Result.Blend = Score;
	if (PackWeight(Ctx, Mode) > 0.0)
	{
		Result.Pack = ChartEmptyFrac(TrialMesh);
	}

	if (Rec)
	{
		const double K = Ctx.Config.Blend.SDBlend;
		const double Sd = JOULE::SD::Distortion(TrialMesh, TrialMesh.V);
		Probe.CandSd = Sd;
		Probe.CandJoule = (K < 1.0) ? (Score - K * Sd) / (1.0 - K) : Sd;
		Probe.CandPack = Result.Pack;
	}

	Probe.EmitCandidate(Score, true, "scored");

	if (OutV)
	{
		*OutV = TrialMesh.V;
	}

	if (OutAdopt)
	{
		OutAdopt->Air = ProbeAir;
		OutAdopt->Chart = std::move(Trial);
		OutAdopt->bFilled = true;
	}

	return Result;
}

static void EmitVerdict(JOULE::FVizSink* Rec, int32 Step, bool bAccepted, const char* Reason, double V0, double VAfter)
{
	if (Rec)
	{
		Rec->Emit(JOULE::Events::Verdict(Step, bAccepted, Reason, V0, VAfter));
	}
}

static void EmitCommitFrame(const JOULE::FBuildContext& Ctx, JOULE::FVizSink* Rec, JOULE::FChart& Chart,
                            const JOULE::FMesh* Air, int32 Step, double VBlend)
{
	if (!Rec)
	{
		return;
	}

	JOULE::FMesh& Mesh = Chart.Mesh;
	const int32 Topo = Rec->NewTopo(Mesh.VRest, Mesh.F);
	EmitFieldConn(Rec, Topo, Ctx, Chart);

	const JOULE::VecX Residual = JOULE::JouleResidualPerElem(Ctx, Chart, Mesh.V);
	std::vector<float> Vpe = ResidualF32(Residual);

	// SLOT-space U (matches the probe): the paired field event streams the stencil in slot ids.
	std::vector<float> Uv = JOULE::MatToF32(Mesh.V);
	std::vector<float> U = JOULE::MatToF32(JOULE::FieldCornerUvSlots(Ctx, Chart, Mesh.V));
	std::vector<float> AUv = Air ? JOULE::MatToF32(Air->V) : std::vector<float>();

	const double KBlend = Ctx.Config.Blend.SDBlend;
	std::vector<float> Sdpe;
	std::vector<float> Comb;
	SdCombF32(Mesh, Residual, KBlend, Sdpe, Comb);

	const int32 ATopo = Air ? Rec->NewTopo(Air->VRest, Air->F) : -1;
	const int32 Bin = Rec->NextBinId();
	if (Bin >= 0)
	{
		Rec->PutBin(Bin, JOULE::PackFrameBin({&Uv, &Vpe, &U, &AUv, &Sdpe, &Comb}));
	}

	JOULE::Events::FIterStats IterStats;
	IterStats.Track = "commit";
	IterStats.Step = Step;
	IterStats.Topo = Topo;
	IterStats.Bin = Bin;
	IterStats.Energy = VBlend;
	IterStats.Joule = (Mesh.NumFaces() > 0) ? JOULE::Distortion(Ctx, Chart, Mesh.V) : 0.0;
	IterStats.Sd = (Mesh.NumFaces() > 0) ? JOULE::SD::Distortion(Mesh, Mesh.V) : 0.0;
	IterStats.K = KBlend;
	IterStats.AirTopo = ATopo;
	IterStats.Phase = "adopted";
	Rec->Emit(JOULE::Events::Iter(IterStats));
}

JOULE::FStepResult JOULE::GreedySlitCut(
	const FBuildContext& Ctx, FChart& Chart, double Thres,
	int32 ProbeIters,
	double WScaf, FSolveMode Mode, int32 SeverDepth,
	FVizSink* Rec, int32 Step)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::CutStep);

	FMesh& Mesh = Chart.Mesh;
	const double V0 = BlendDistortion(Ctx, Chart, Mesh.V);

	const double PackW = PackWeight(Ctx, Mode);
	const double Empty0 = PackW > 0.0 ? ChartEmptyFrac(Mesh) : 0.0;

	std::vector<FSlit> Cands;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::CutCandidates);
		const auto CandStart = std::chrono::steady_clock::now();

		Cands = SeededPathSlits(Ctx, Mesh);

		const double CandMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - CandStart).count();
		JOULE_LOG(Display, CutCand, "Step %d: %.1f ms -> %d candidates", Step, CandMs, static_cast<int32>(Cands.size()));
	}

	const int32 CandCount = static_cast<int32>(Cands.size());
	JOULE_LOG(Display, Solve, "Scoring %d candidates...", CandCount);

	if (Rec)
	{
		Rec->Emit(Events::StepBegin(Step, CandCount));

		const double K = Ctx.Config.Blend.SDBlend;
		const double Sd0 = SD::Distortion(Mesh, Mesh.V);
		const double Joule0 = (K < 1.0) ? (V0 - K * Sd0) / (1.0 - K) : Sd0;
		Rec->Emit(Events::Baseline(Step, V0, Joule0, Sd0, Empty0, Thres, PackW, K));
	}

	std::vector<double> Score(CandCount, std::numeric_limits<double>::infinity());

	// Per-candidate UV empty-space fraction (packing cost).
	std::vector<double> Pack(CandCount, 0.0);

	const bool bAllowSever = Ctx.Config.Sever.bAllow;

	std::vector<char> CandSevered(bAllowSever ? CandCount : 0);

	std::vector<FAdoptState> CandAdopt(CandCount);

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::ProbeRound);
		const auto ProbeStart = std::chrono::steady_clock::now();

		ParallelFor(CandCount, [&](int32 i)
		{
			const std::optional<FProbeScore> Result = ScoreSlit(
				Ctx, Chart, Cands[i], ProbeIters, WScaf, Mode,
				Rec, Step, i, nullptr, &CandAdopt[i]
			);

			if (Result)
			{
				Score[i] = Result->Blend;
				Pack[i] = Result->Pack;
				if (bAllowSever && Result->bSevered)
				{
					CandSevered[i] = 1;
				}
			}
		}, EParallelForFlags::Unbalanced);

		const double ProbeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ProbeStart).count();
		JOULE_LOG(Display, ProbeRound, "Step %d: %.1f ms -> %d candidates", Step, ProbeMs, CandCount);
	}

	// The probes have joined and nothing is committed yet: the one place a step may stop
	if (CancelRequested(Ctx))
	{
		FStepResult Cancelled;
		Cancelled.bCancelled = true;
		return Cancelled;
	}

	std::optional<FSlit> Best;

	double BestScore = 0.0;

	int32 BestIndex = -1;
	{
		double BestKey = std::numeric_limits<double>::infinity();
		for (int32 i = 0; i < CandCount; ++i)
		{
			if (!std::isfinite(Score[i]))
			{
				continue;
			}

			const double Key = Score[i] + PackW * Pack[i];
			if (!Best || Key < BestKey)
			{
				Best = Cands[i];
				BestKey = Key;
				BestIndex = i;
				BestScore = Score[i];
			}
		}
	}

	if (!Best || BestIndex < 0)
	{
		JOULE_LOG(Display, Solve, "No admissible candidate");
		EmitVerdict(Rec, Step, false, "no admissible candidate", V0, V0);
		return {false, {}};
	}

	if (Rec)
	{
		Rec->Emit(Events::Selected(Step, BestIndex));
	}

	const FSlit BestSlit = *Best;
	JOULE_LOG(Display, Solve, "Best slit(seed %d) probe dE=%g  (%d scored)", BestSlit.SeedVert, BestScore - V0, CandCount);

	if ((BestScore + PackW * Pack[BestIndex]) - (V0 + PackW * Empty0) >= -Thres)
	{
		// STOP: no candidate beats no-cut by Thres.
		JOULE_LOG(Display, Solve, "Below threshold -> stop%hs", PackW > 0.0 ? " (packing-penalized: cut's gain doesn't justify its UV empty-space)" : "");
		EmitVerdict(Rec, Step, false, "below threshold (probe didn't beat no-cut)", V0, BestScore);
		return {false, BestSlit};
	}

	if (bAllowSever && BestIndex < static_cast<int32>(CandSevered.size()) && CandSevered[BestIndex])
	{
		if (SeverDepth >= Ctx.Config.Sever.DepthCap)
		{
			JOULE_LOG(Display, Solve, "Sever winner but depth cap (%d>=%d) -> stop", SeverDepth, Ctx.Config.Sever.DepthCap);
			EmitVerdict(Rec, Step, false, "sever winner past depth cap", V0, BestScore);
			return {false, BestSlit};
		}

		FChart Snapshot = Chart.Snapshot();
		RegionSlitCut(Ctx, Chart, BestSlit);
		std::vector<FChart> Charts;
		const bool bSplit = SplitChart(Chart, Charts);

		if (!bSplit || static_cast<int32>(Charts.size()) < 2)
		{
			// Didn't actually sever -> fall through to the normal commit.
			Chart.Restore(std::move(Snapshot));
		}
		else
		{
			JOULE_LOG(Display, Solve, "Committed (SEVER -> %d charts, E=%g)", static_cast<int32>(Charts.size()), BestScore);
			EmitVerdict(Rec, Step, true, "committed (sever)", V0, BestScore);

			FStepResult Result{true, BestSlit};
			Result.bSevered = true;
			Result.Charts = std::move(Charts);
			return Result;
		}
	}

	if ((CandSevered.empty() || !CandSevered[BestIndex]) && BestIndex < static_cast<int32>(CandAdopt.size()) && CandAdopt[BestIndex].bFilled)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::CutCommit);
		JOULE_LOG(Display, Solve, "Committing (adopt fork %d)...", BestIndex);

		FChart Snapshot = Chart.Snapshot();
		Chart.Replace(std::move(CandAdopt[BestIndex].Chart));
		const std::optional<FMesh>& Air = CandAdopt[BestIndex].Air;

		const double VNew = BestScore;
		const FCommitVerdict Verdict = EvaluateCommit(Ctx, Chart, Air, V0, Empty0, VNew, Pack[BestIndex], PackW, Thres);

		if (Verdict.bAccept)
		{
			JOULE_LOG(Display, Solve, "Committed (adopted): E=%g", VNew);

			EmitCommitFrame(Ctx, Rec, Chart, Air ? &*Air : nullptr, Step, VNew);
			EmitVerdict(Rec, Step, true, "committed", V0, VNew);
			return {true, BestSlit};
		}

		JOULE_LOG(Display, Solve, "Reverted (adopt; valid=%d, E=%g)", static_cast<int32>(Verdict.bValid), VNew);
		EmitVerdict(Rec, Step, false, Verdict.bValid ? "reverted: not beneficial under air barrier"
		                                             : "reverted: invalid (air/inversion/topology)", V0, VNew);
		Chart.Restore(std::move(Snapshot));
		return {false, BestSlit};
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::CutCommit);
	JOULE_LOG(Display, Solve, "Committing (bijective solve)...");

	FChart Snapshot = Chart.Snapshot();
	const size_t LoopsBefore = BoundaryLoops(Mesh).size();
	RegionSlitCut(Ctx, Chart, BestSlit);

	if (!IsPlanarChart(Mesh) || BoundaryLoops(Mesh).size() > LoopsBefore)
	{
		JOULE_LOG(Display, Solve, "Crossing/interior slit (non-disk boundary) -> reverted");
		EmitVerdict(Rec, Step, false, "reverted: non-disk boundary", V0, V0);
		Chart.Restore(std::move(Snapshot));
		return {false, BestSlit};
	}

	ColdReinit(Mesh);
	const std::optional<FMesh> Air = BijectiveSolveVSymBlock(
		Ctx, Chart, WScaf, GCommitSolveIters, GSolveTol, true, false,
		Rec, "commit", Step, -1, false
	);

	const double VNew = BlendDistortion(Ctx, Chart, Mesh.V);
	const double PackNew = PackW > 0.0 ? ChartEmptyFrac(Mesh) : 0.0;
	const FCommitVerdict Verdict = EvaluateCommit(Ctx, Chart, Air, V0, Empty0, VNew, PackNew, PackW, Thres);

	// All fine?
	if (Verdict.bAccept)
	{
		if (PackW > 0.0)
		{
			JOULE_LOG(Display, Pack, "Empty %g -> %g (w=%g)", Empty0, PackNew, PackW);
		}

		JOULE_LOG(Display, Solve, "Committed: E=%g", VNew);
		EmitVerdict(Rec, Step, true, "committed", V0, VNew);
		return {true, BestSlit};
	}

	JOULE_LOG(Display, Solve, "Reverted (valid=%d, E=%g)", static_cast<int32>(Verdict.bValid), VNew);
	EmitVerdict(Rec, Step, false, Verdict.bValid ? "reverted: not beneficial under air barrier"
	                                             : "reverted: invalid (air/inversion/topology)", V0, VNew);

	Chart.Restore(std::move(Snapshot));
	return {false, BestSlit};
}

JOULE::FCutTrace JOULE::OptimizeWithSlits(const FBuildContext& Ctx, FChart& Chart, int32 MaxCuts,
                                          int32 GeomIter, int32 ProbeIters,
                                          double Thres, double WScaf,
                                          FSolveMode Mode, std::vector<FChart>* SeverOut, int32 SeverDepth, FVizSink* Rec)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::CutLoop);

	FMesh& Mesh = Chart.Mesh;
	const int32 Res = Chart.Field.ResolveFrame(Ctx, Mesh).Res;

	if (Rec)
	{
		Rec->Emit(Events::Meta(Res, Mesh.NumVerts(), Mesh.NumFaces(), MaxCuts,
		                       Ctx.Config.Blend.bDimensionless, Ctx.Config.Blend.SDBlend));
	}

	JOULE_LOG(Display, Init, "V=%d F=%d res=%d solving (bijective)...", Mesh.NumVerts(), Mesh.NumFaces(), Res);

	{
		const auto RelaxStart = std::chrono::steady_clock::now();
		BijectiveSolveVSymBlock(Ctx, Chart, WScaf, GeomIter, GSolveTol, true, false, Rec, "init", -1);
		const double RelaxMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - RelaxStart).count();
		JOULE_LOG(Display, InitRelax, "First relax: %.1f ms", RelaxMs);
	}

	JOULE_LOG(Display, Init, "JOULE=%g SD=%g comps=%d", Distortion(Ctx, Chart, Mesh.V), SD::Distortion(Mesh, Mesh.V), NumComponents(Mesh));

	FCutTrace Trace;
	Trace.Joule.push_back(Distortion(Ctx, Chart, Mesh.V));
	Trace.Sd.push_back(SD::Distortion(Mesh, Mesh.V));
	Trace.Comps.push_back(NumComponents(Mesh));

	if (CancelRequested(Ctx))
	{
		return Trace;
	}

	for (int32 Step = 0; Step < MaxCuts; ++Step)
	{
		JOULE_LOG(Display, Solve, "[step %d/%d]", Step + 1, MaxCuts);
		FStepResult Result = GreedySlitCut(Ctx, Chart, Thres, ProbeIters, WScaf, Mode, SeverDepth, Rec, Step);

		if (Result.bCancelled)
		{
			break;
		}

		if (!Result.bApplied)
		{
			JOULE_LOG(Display, Stop, "No beneficial slit after %d cut(s)", Step);
			break;
		}

		if (Result.bSevered)
		{
			Trace.Slits.push_back(Result.Slit);
			if (SeverOut)
			{
				*SeverOut = std::move(Result.Charts);
			}
			JOULE_LOG(Display, Solve, "[slit %d] (seed %d) -> SEVERED into sub-charts", Step + 1, Result.Slit.SeedVert);
			break;
		}

		Trace.Joule.push_back(Distortion(Ctx, Chart, Mesh.V));
		Trace.Sd.push_back(SD::Distortion(Mesh, Mesh.V));
		Trace.Comps.push_back(NumComponents(Mesh));
		Trace.Slits.push_back(Result.Slit);
		JOULE_LOG(Display, Solve, "[slit %d] (seed %d) -> JOULE=%g SD=%g comps=%d", Step + 1, Result.Slit.SeedVert,
		          Trace.Joule.back(), Trace.Sd.back(), Trace.Comps.back());
	}

	JOULE_LOG(Display, Done, "%d slits, JOULE=%g", static_cast<int32>(Trace.Slits.size()), Trace.Joule.back());

	{
		const VecX Residual = JouleResidualPerElem(Ctx, Chart, Mesh.V);
		const double Mean = Distortion(Ctx, Chart, Mesh.V);
		double TotalArea   = 0;
		double HotArea3    = 0;
		double HotArea5    = 0;
		double MaxResidual = 0;

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0)).transpose();
			const Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1)).transpose();
			const Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2)).transpose();
			const double Area = JOULE::Geometry::TriArea3(A, B, C);

			TotalArea += Area;
			MaxResidual = std::max(MaxResidual, Residual(Tri));

			if (Residual(Tri) > GHotResidualLow * Mean)
			{
				HotArea3 += Area;
			}
			if (Residual(Tri) > GHotResidualHigh * Mean)
			{
				HotArea5 += Area;
			}
		}

		if (TotalArea > 0)
		{
			JOULE_LOG(Display, Residual, "JOULE mean=%g max=%g (%gx mean); hot area >3x=%g%% >5x=%g%%",
			          Mean, MaxResidual, MaxResidual / std::max(Mean, 1e-30), 100.0 * HotArea3 / TotalArea, 100.0 * HotArea5 / TotalArea);
		}
	}

	if (Rec)
	{
		Rec->Emit(Events::Done(static_cast<int32>(Trace.Slits.size()), Trace.Joule.empty() ? 0.0 : Trace.Joule.back(), 0.0));
	}

	return Trace;
}
