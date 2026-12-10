// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/**
 * CharacterCreationTools.TattooBuilder.Benchmark.Internals (EngineFilter): GPU compositor internals, written to -TSBaselineDir
 * (or Saved/TattooBuilder/Benchmarks) as internals_*.csv:
 * - internals_drag.csv: one layer dragged per update, GPU ms and path counters per mode (base = full recomposite with separate
 *   pad and resolve, fuse, dirty, dirty+fuse; CharacterEditTools.TattooBuilder.DirtyRect / FuseResolve), and the max difference
 *   of the final maps vs a full recomposite;
 * - internals_dirty_correctness.csv: the dirty-rect edit sequence, every edit compared with a full recomposite;
 * - internals_residency.csv: coverage maps and render-target pool after 4K bakes with and without bCacheCoverage;
 * - internals_stamp_drag.csv: stamp drag (a new projection per sample).
 * Memory columns come from GRenderTargetPool and the RHI memory stats only, so the benchmark runs the same on every RHI.
 */

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Sort.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RHIStats.h"
#include "DynamicRHI.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderCompositorInternalsTestUtils.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestGates.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTimings.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"

namespace UE::CharacterEditTools::Tattoo::Internals
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorInternalsTests;

	struct FCounters
	{
		int64 PoolCount = 0;
		int64 PoolKB = 0;
		int64 NonStreamingKB = 0;
		int64 UsedLocalMB = 0;
		int64 FullSurfaces = 0;
		int64 DirtySurfaces = 0;
		int64 SkippedSurfaces = 0;
		int64 ResolvedKPixels = 0;
		int64 AccumulatedKPixels = 0;

		/** Pool and RHI counters, plus InGpu's path counters when given. */
		static FCounters Read(const FCharacterTattooBuilderGPUCompositor* InGpu, bool bInFreeUnusedPool = false)
		{
			FCounters Out;
			uint32 Count = 0, PoolKB = 0, UsedKB = 0;
			ENQUEUE_RENDER_COMMAND(TattooInternalsReadPool)([&Count, &PoolKB, &UsedKB, bInFreeUnusedPool](FRHICommandListImmediate&)
			{
				if (bInFreeUnusedPool)
				{
					GRenderTargetPool.FreeUnusedResources();
				}
				GRenderTargetPool.GetStats(Count, PoolKB, UsedKB);
			});
			FlushRenderingCommands();
			Out.PoolCount = Count;
			Out.PoolKB = PoolKB;
			Out.NonStreamingKB = static_cast<int64>(GRHIGlobals.NonStreamingTextureMemorySizeInKB);
			FRHIMemoryStats Memory;
			RHIGetMemoryStats(Memory);
			Out.UsedLocalMB = static_cast<int64>(Memory.UsedLocal >> 20);
			if (InGpu)
			{
				const FCharacterTattooBuilderGPUCompositor::FCacheStats Stats = InGpu->GetCacheStats();
				Out.FullSurfaces = Stats.FullSurfaces;
				Out.DirtySurfaces = Stats.DirtySurfaces;
				Out.SkippedSurfaces = Stats.SkippedSurfaces;
				Out.ResolvedKPixels = Stats.ResolvedKPixels;
				Out.AccumulatedKPixels = Stats.AccumulatedKPixels;
			}
			return Out;
		}

		FCounters operator-(const FCounters& InO) const
		{
			FCounters D;
			D.PoolCount = PoolCount - InO.PoolCount;
			D.PoolKB = PoolKB - InO.PoolKB;
			D.NonStreamingKB = NonStreamingKB - InO.NonStreamingKB;
			D.UsedLocalMB = UsedLocalMB - InO.UsedLocalMB;
			D.FullSurfaces = FullSurfaces - InO.FullSurfaces;
			D.DirtySurfaces = DirtySurfaces - InO.DirtySurfaces;
			D.SkippedSurfaces = SkippedSurfaces - InO.SkippedSurfaces;
			D.ResolvedKPixels = ResolvedKPixels - InO.ResolvedKPixels;
			D.AccumulatedKPixels = AccumulatedKPixels - InO.AccumulatedKPixels;
			return D;
		}
	};

	struct FStats
	{
		TArray<double> V;
		void Add(double InValue)
		{
			if (InValue >= 0.0)
			{
				V.Add(InValue);
			}
		}
		double Mean() const
		{
			double Sum = 0.0;
			for (double X : V)
			{
				Sum += X;
			}
			return V.IsEmpty() ? -1.0 : Sum / V.Num();
		}
		double Pct(double InP) const
		{
			if (V.IsEmpty())
			{
				return -1.0;
			}
			TArray<double> S = V;
			Algo::Sort(S);
			return S[FMath::Clamp(FMath::CeilToInt32(InP * S.Num()) - 1, 0, S.Num() - 1)];
		}
	};

	struct FMode
	{
		const TCHAR* Name;
		int32 DirtyRect;
		int32 Fuse;
	};

	static void ApplyMode(const FMode& InMode)
	{
		SetCVarInt(DirtyRectCVar, InMode.DirtyRect);
		SetCVarInt(FuseResolveCVar, InMode.Fuse);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkInternalsTest, "CharacterCreationTools.TattooBuilder.Benchmark.Internals",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderBenchmarkInternalsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Internals;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("Benchmark.Internals"));
	}
	const FScopedCompositorCVars CVars;
	const UE::CharacterEditTools::Tattoo::Tests::FScopedEndOfPipeGpuTimestamps EndOfPipeTimestamps;
	UE::CharacterEditTools::Tattoo::Tests::AddGpuEnvironmentInfo(*this);

	// Artwork: 8 seeded 512 px textures.
	const TArray<TStrongObjectPtr<UTexture2D>> Artworks = MakeArtworks();
	const TArray<FSurfaceCase> Surfaces = MakeSurfaceCases();
	auto MakeLayers = [&Artworks](int32 InNumLayers)
	{
		return MakeSeededLayers(Artworks, InNumLayers);
	};

	const FMode Modes[] = { { TEXT("base"), 0, 0 }, { TEXT("fuse"), 0, 1 }, { TEXT("dirty"), 1, 0 }, { TEXT("dirty+fuse"), 1, 1 } };
	const int32 Resolutions[] = { 2048, 4096 };
	const int32 LayerCounts[] = { 1, 10, 30 };
	constexpr int32 DragSamples = 30;
	int64 Revision = 1;
	const FString Dir = GetArtifactDir();

	// --- 1. Drag: one layer moved per update ---------------------------------------------------------------------------------
	FString DragCsv = TEXT("surface,resolution,layers,mode,samples,gpu_mean_ms,gpu_p50_ms,gpu_p95_ms,rt_mean_ms,gt_mean_ms,wall_mean_ms,")
		TEXT("stage_composite_ms,stage_pad_ms,stage_transfer_ms,stage_resolve_ms,stage_mask_ms,stage_gpu_wall_ms,")
		TEXT("pool_rt_delta,full_surfaces,dirty_surfaces,skipped_surfaces,")
		TEXT("resolved_kpx_per_update,accumulated_kpx_per_update,max_abs_diff_vs_full,pixels_over_1e-3,batch_wall_ms_per_update\n");
	for (const int32 Resolution : Resolutions)
	{
		for (const FSurfaceCase& Surface : Surfaces)
		{
			for (const int32 NumLayers : LayerCounts)
			{
				const TArray<FCharacterTattooBuilderCompositeLayer> Initial = MakeLayers(NumLayers);
				const int32 Dragged = NumLayers / 2;
				auto LayersAt = [&Initial, Dragged](int32 InSample)
				{
					TArray<FCharacterTattooBuilderCompositeLayer> Layers = Initial;
					Layers[Dragged].Center += FVector2f(0.0025f, 0.0015f) * InSample;
					Layers[Dragged].AngleRadians += FMath::DegreesToRadians(0.5f) * InSample;
					return Layers;
				};
				// Reference: full recomposite of the final drag state (fresh compositor, base mode).
				TArray<FLinearColor> RefColor, RefAlpha;
				const bool bCompare = Resolution == 2048 || NumLayers == 10;
				if (bCompare)
				{
					ApplyMode(Modes[0]);
					FTargets Targets(Resolution);
					FCharacterTattooBuilderGPUCompositor Gpu;
					FCharacterTattooBuilderCompositeRequest Request;
					Request.Revision = Revision++;
					Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, LayersAt(DragSamples), Targets));
					FCharacterTattooBuilderCompositeStats Stats;
					if (!SubmitAndWait(Gpu, MoveTemp(Request), &Stats) || !Stats.bSucceeded
						|| !ReadTarget(Targets.Color.Get(), RefColor) || !ReadTarget(Targets.Alpha.Get(), RefAlpha))
					{
						AddError(FString::Printf(TEXT("%s %d %d layers: reference composite or readback failed."), *Surface.Name, Resolution, NumLayers));
						return false;
					}
				}
				for (const FMode& Mode : Modes)
				{
					ApplyMode(Mode);
					FTargets Targets(Resolution);
					TSharedPtr<FCharacterTattooBuilderGPUCompositor> Gpu = MakeShared<FCharacterTattooBuilderGPUCompositor>();
					// Cold (coverage maps, PSOs, transient heaps), then one warm-up update.
					for (int32 Warm = 0; Warm < 2; ++Warm)
					{
						FCharacterTattooBuilderCompositeRequest Request;
						Request.Revision = Revision++;
						Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, LayersAt(0), Targets));
						FCharacterTattooBuilderCompositeStats Stats;
						if (!SubmitAndWait(*Gpu, MoveTemp(Request), &Stats) || !Stats.bSucceeded)
						{
							AddError(FString::Printf(TEXT("%s %d %d layers %s: warm-up composite failed."), *Surface.Name, Resolution, NumLayers, Mode.Name));
							return false;
						}
					}
					FStats GpuMs, RtMs, GtMs, WallMs;
					const FCounters Before = FCounters::Read(Gpu.Get());
					for (int32 Sample = 1; Sample <= DragSamples; ++Sample)
					{
						FCharacterTattooBuilderCompositeRequest Request;
						Request.Revision = Revision++;
						Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, LayersAt(Sample), Targets));
						FCharacterTattooBuilderCompositeStats Stats;
						const double Start = FPlatformTime::Seconds();
						if (!SubmitAndWait(*Gpu, MoveTemp(Request), &Stats) || !Stats.bSucceeded)
						{
							AddError(FString::Printf(TEXT("%s %d %d layers %s sample %d: drag composite failed."), *Surface.Name, Resolution, NumLayers, Mode.Name, Sample));
							return false;
						}
						WallMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
						GpuMs.Add(Stats.GpuMs);
						RtMs.Add(Stats.RenderThreadMs);
						GtMs.Add(Stats.GameThreadMs);
					}
					const FCounters Delta = FCounters::Read(Gpu.Get()) - Before;
					// Throughput: the same drag submitted back to back, one flush (GPU-bound when the GPU is the slower side).
					double BatchMsPerUpdate = -1.0;
					{
						const double Start = FPlatformTime::Seconds();
						for (int32 Sample = DragSamples - 1; Sample >= 1; --Sample)
						{
							FCharacterTattooBuilderCompositeRequest Request;
							Request.Revision = Revision++;
							Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, LayersAt(Sample), Targets));
							Gpu->Submit(MoveTemp(Request), FOnCharacterTattooBuilderCompositeDone());
						}
						{
							FCharacterTattooBuilderCompositeRequest Request;
							Request.Revision = Revision++;
							Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, LayersAt(DragSamples), Targets));
							SubmitAndWait(*Gpu, MoveTemp(Request));
						}
						BatchMsPerUpdate = (FPlatformTime::Seconds() - Start) * 1000.0 / DragSamples;
					}
					FPixelDiff Diff;
					Diff.MaxAbs = -1.0f;
					if (bCompare)
					{
						TArray<FLinearColor> Color, Alpha;
						if (!ReadTarget(Targets.Color.Get(), Color) || !ReadTarget(Targets.Alpha.Get(), Alpha))
						{
							AddError(FString::Printf(TEXT("%s %d %d layers %s: drag output readback failed."), *Surface.Name, Resolution, NumLayers, Mode.Name));
							return false;
						}
						const FPixelDiff C = ComparePixels(Color, RefColor);
						const FPixelDiff A = ComparePixels(Alpha, RefAlpha);
						Diff.MaxAbs = FMath::Max(C.MaxAbs, A.MaxAbs);
						Diff.Over = C.Over + A.Over;
						if (Diff.MaxAbs > 2e-3f)
						{
							AddError(FString::Printf(TEXT("%s %d %d layers %s: after the drag, max |diff| vs a full recomposite = %g (%lld px over 1e-3)."), *Surface.Name, Resolution,
								NumLayers, Mode.Name, Diff.MaxAbs, Diff.Over));
						}
					}
					// Stage breakdown: a few more samples with stage timestamps (serialised graph).
					Gpu->SetCollectStageTimings(true);
					FStats Composite, Pad, Transfer, Resolve, Mask, StageWall;
					for (int32 Sample = 0; Sample < 8; ++Sample)
					{
						FCharacterTattooBuilderCompositeRequest Request;
						Request.Revision = Revision++;
						Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, LayersAt(DragSamples + 1 + Sample), Targets));
						if (!SubmitAndWait(*Gpu, MoveTemp(Request)))
						{
							AddError(FString::Printf(TEXT("%s %d %d layers %s: stage-timing composite failed."), *Surface.Name, Resolution, NumLayers, Mode.Name));
							return false;
						}
						const FCharacterTattooBuilderStageTimings& T = Gpu->GetLastStageTimings();
						Composite.Add(T.CompositeMs);
						Pad.Add(T.PadMs);
						Transfer.Add(T.TransferMs);
						Resolve.Add(T.ResolveMs);
						Mask.Add(T.MaskMs);
						StageWall.Add(T.GpuWallMs);
					}
					Gpu.Reset();
					FlushRenderingCommands();
					DragCsv += FString::Printf(TEXT("%s,%d,%d,%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%lld,%lld,%lld,%lld,%.1f,%.1f,%g,%lld,%.4f\n"),
						*Surface.Name, Resolution, NumLayers, Mode.Name, DragSamples, GpuMs.Mean(), GpuMs.Pct(0.5), GpuMs.Pct(0.95), RtMs.Mean(), GtMs.Mean(), WallMs.Mean(),
						Composite.Mean(), Pad.Mean(), Transfer.Mean(), Resolve.Mean(), Mask.Mean(), StageWall.Mean(),
						Delta.PoolCount,
						Delta.FullSurfaces, Delta.DirtySurfaces, Delta.SkippedSurfaces, double(Delta.ResolvedKPixels) / DragSamples, double(Delta.AccumulatedKPixels) / DragSamples,
						Diff.MaxAbs, Diff.Over, BatchMsPerUpdate);
				}
			}
		}
	}
	if (!FFileHelper::SaveStringToFile(DragCsv, *FPaths::Combine(Dir, TEXT("internals_drag.csv"))))
	{
		AddError(TEXT("Failed to write internals_drag.csv."));
		return false;
	}

	// --- 2. Dirty-rect correctness over an edit sequence (2K): every edit compared with a full recomposite --------------------
	{
		FString EditCsv = TEXT("surface,step,edit,mode,max_abs_diff,pixels_over_1e-3,dirty_surfaces,skipped_surfaces,full_surfaces\n");
		const int32 Resolution = 2048;
		for (const FSurfaceCase& Surface : Surfaces)
		{
			TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeLayers(12);
			const TArray<FEdit> Edits = MakeEditSequence(Artworks);
			for (const FMode& Mode : { Modes[2], Modes[3] })
			{
				ApplyMode(Mode);
				FTargets Targets(Resolution);
				FTargets RefTargets(Resolution);
				FCharacterTattooBuilderGPUCompositor Gpu;
				TArray<FCharacterTattooBuilderCompositeLayer> Current = Layers;
				{
					FCharacterTattooBuilderCompositeRequest Request;
					Request.Revision = Revision++;
					Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, Current, Targets));
					SubmitAndWait(Gpu, MoveTemp(Request));
				}
				int32 Step = 0;
				for (const FEdit& Edit : Edits)
				{
					Edit.Apply(Current);
					const FCounters Before = FCounters::Read(&Gpu);
					{
						FCharacterTattooBuilderCompositeRequest Request;
						Request.Revision = Revision++;
						Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, Current, Targets));
						if (!SubmitAndWait(Gpu, MoveTemp(Request)))
						{
							AddError(FString::Printf(TEXT("Dirty-rect %s %s step %d (%s): update composite failed."), *Surface.Name, Mode.Name, Step, Edit.Name));
							return false;
						}
					}
					const FCounters Delta = FCounters::Read(&Gpu) - Before;
					// Reference with the dirty path off (fresh compositor, so no history).
					ApplyMode(Modes[0]);
					{
						FCharacterTattooBuilderGPUCompositor RefGpu;
						FCharacterTattooBuilderCompositeRequest Request;
						Request.Revision = Revision++;
						Request.Surfaces.Add(MakeCaseSurface(Surface, Resolution, Current, RefTargets));
						if (!SubmitAndWait(RefGpu, MoveTemp(Request)))
						{
							AddError(FString::Printf(TEXT("Dirty-rect %s %s step %d (%s): full reference composite failed."), *Surface.Name, Mode.Name, Step, Edit.Name));
							return false;
						}
					}
					ApplyMode(Mode);
					TArray<FLinearColor> C, A, RC, RA;
					if (!ReadTarget(Targets.Color.Get(), C) || !ReadTarget(Targets.Alpha.Get(), A)
						|| !ReadTarget(RefTargets.Color.Get(), RC) || !ReadTarget(RefTargets.Alpha.Get(), RA))
					{
						AddError(FString::Printf(TEXT("Dirty-rect %s %s step %d (%s): target/reference readback failed."), *Surface.Name, Mode.Name, Step, Edit.Name));
						return false;
					}
					const FPixelDiff DC = ComparePixels(C, RC);
					const FPixelDiff DA = ComparePixels(A, RA);
					const float MaxAbs = FMath::Max(DC.MaxAbs, DA.MaxAbs);
					if (MaxAbs > 2e-3f)
					{
						AddError(FString::Printf(TEXT("Dirty-rect %s %s step %d (%s): max |diff| vs full = %g."), *Surface.Name, Mode.Name, Step, Edit.Name, MaxAbs));
					}
					EditCsv += FString::Printf(TEXT("%s,%d,%s,%s,%g,%lld,%lld,%lld,%lld\n"), *Surface.Name, Step, Edit.Name, Mode.Name, MaxAbs, DC.Over + DA.Over, Delta.DirtySurfaces,
						Delta.SkippedSurfaces, Delta.FullSurfaces);
					++Step;
				}
			}
		}
		if (!FFileHelper::SaveStringToFile(EditCsv, *FPaths::Combine(Dir, TEXT("internals_dirty_correctness.csv"))))
		{
			AddError(TEXT("Failed to write internals_dirty_correctness.csv."));
			return false;
		}
	}

	// --- 3. Coverage residency after 4K bakes (bCacheCoverage true / false) --------------------------------------------------
	{
		FString ResCsv = TEXT("surface,bake_cache_coverage,phase,coverage_maps,largest_res,pool_rt_count,pool_kb,nonstreaming_tex_kb,used_local_mb,bake_gpu_ms,bake_wall_ms\n");
		for (const FSurfaceCase& Surface : Surfaces)
		{
			if (!Surface.Transfer)
			{
				continue;
			}
			for (const bool bCacheCoverage : { true, false })
			{
				ApplyMode(Modes[3]);
				const FCounters Start = FCounters::Read(nullptr, /*bFreeUnusedPool*/ true);
				FCharacterTattooBuilderGPUCompositor Gpu;
				const TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeLayers(10);
				FTargets Live(2048);
				{
					FCharacterTattooBuilderCompositeRequest Request;
					Request.Revision = Revision++;
					Request.Surfaces.Add(MakeCaseSurface(Surface, 2048, Layers, Live));
					SubmitAndWait(Gpu, MoveTemp(Request));
				}
				auto Row = [&](const TCHAR* InPhase, double InGpu, double InWall)
				{
					const FCounters Now = FCounters::Read(nullptr, /*bFreeUnusedPool*/ true) - Start;
					const FCharacterTattooBuilderGPUCompositor::FCacheStats Cache = Gpu.GetCacheStats();
					ResCsv += FString::Printf(TEXT("%s,%d,%s,%d,%d,%lld,%lld,%lld,%lld,%.3f,%.3f\n"), *Surface.Name, bCacheCoverage ? 1 : 0, InPhase, Cache.CoverageMaps,
						Cache.LargestResolution, Now.PoolCount, Now.PoolKB, Now.NonStreamingKB, Now.UsedLocalMB, InGpu, InWall);
				};
				Row(TEXT("after_live_2k"), -1.0, -1.0);
				for (int32 Bake = 0; Bake < 2; ++Bake)
				{
					FTargets BakeTargets(4096);
					FCharacterTattooBuilderCompositeRequest Request;
					Request.Revision = Revision++;
					Request.bCacheCoverage = bCacheCoverage;
					Request.bKeepTargetHistory = false;
					Request.Surfaces.Add(MakeCaseSurface(Surface, 4096, Layers, BakeTargets));
					FCharacterTattooBuilderCompositeStats Stats;
					const double T0 = FPlatformTime::Seconds();
					SubmitAndWait(Gpu, MoveTemp(Request), &Stats);
					const double Wall = (FPlatformTime::Seconds() - T0) * 1000.0;
					BakeTargets.Color->ReleaseResource();
					BakeTargets.Alpha->ReleaseResource();
					FlushRenderingCommands();
					Row(Bake == 0 ? TEXT("after_bake1_4k") : TEXT("after_bake2_4k"), Stats.GpuMs, Wall);
				}
				// Back to live editing at 2K.
				for (int32 Edit = 0; Edit < 3; ++Edit)
				{
					FCharacterTattooBuilderCompositeRequest Request;
					Request.Revision = Revision++;
					TArray<FCharacterTattooBuilderCompositeLayer> Moved = Layers;
					Moved[0].Center.X += 0.01f * (Edit + 1);
					Request.Surfaces.Add(MakeCaseSurface(Surface, 2048, Moved, Live));
					SubmitAndWait(Gpu, MoveTemp(Request));
				}
				Row(TEXT("after_3_live_edits"), -1.0, -1.0);
			}
		}
		if (!FFileHelper::SaveStringToFile(ResCsv, *FPaths::Combine(Dir, TEXT("internals_residency.csv"))))
		{
			AddError(TEXT("Failed to write internals_residency.csv."));
			return false;
		}
	}

	// --- 4. Stamp drag: a new projection (patch / occluders / triangle list objects) per sample, as the tool produces ----------
	{
		FString StampCsv = TEXT("mode,resolution,mesh_triangles,samples,gpu_mean_ms,rt_mean_ms,wall_mean_ms,pool_rt_delta,stamp_buffer_cache_entries\n");
		ApplyMode(Modes[0]);
		const FTestMesh Mesh = MakeFlatMesh(FVector2f(-20.0f, -20.0f), FVector2f(20.0f, 20.0f), 0.0f, 96, FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f));
		const TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> Geometry = Mesh.MakeGeometry(TEXT("TattooInternalsStampSheet"));
		TArray<int32> AllTriangles;
		for (int32 Index = 0; Index < Mesh.NumTriangles(); ++Index)
		{
			AllTriangles.Add(Index);
		}
		for (const int32 Resolution : Resolutions)
		{
			for (const TCHAR* StampMode : { TEXT("patch_cpu"), TEXT("projector_gpu") })
			{
				const bool bProjector = FCString::Strcmp(StampMode, TEXT("projector_gpu")) == 0;
				FTargets Targets(Resolution);
				FCharacterTattooBuilderGPUCompositor Gpu;
				auto MakeRequest = [&](int32 InSample)
				{
					const FCharacterTattooBuilderStampProjector Projector = MakeProjector(FVector3f(-8.0f + 0.4f * InSample, 2.0f, 0.0f), FVector3f(0.0f, 0.0f, 1.0f),
						FVector3f(1.0f, 0.0f, 0.0f), FVector2f(8.0f, 6.0f), 5.0f, 0.25f, 3.0f * InSample);
					FCharacterTattooBuilderCompositeStamp Stamp;
					if (bProjector)
					{
						TSharedPtr<FCharacterTattooBuilderStampOccluders> Occluders = MakeShared<FCharacterTattooBuilderStampOccluders>();
						Occluders->Key = FString::Printf(TEXT("TattooInternalsOcc%d"), InSample);
						Mesh.AppendTrianglePositions(Occluders->Positions);
						Stamp = MakeProjectorStamp(Artworks[2].Get(), Projector, AllTriangles, Occluders, Geometry, 1.0f, 0);
					}
					else
					{
						Stamp = MakePatchStamp(Artworks[2].Get(), ClipToProjector(Mesh, Projector), 1.0f, 0.25f, 0);
					}
					FCharacterTattooBuilderCompositeRequest Request;
					Request.Revision = Revision++;
					FCharacterTattooBuilderSurfaceRequest Surface = MakeSurfaceRequest(TEXT("Face"), Resolution, MakeLayers(10), Targets);
					Surface.Stamps.Add(MoveTemp(Stamp));
					Request.Surfaces.Add(MoveTemp(Surface));
					return Request;
				};
				for (int32 Warm = 0; Warm < 2; ++Warm)
				{
					SubmitAndWait(Gpu, MakeRequest(0));
				}
				FStats GpuMs, RtMs, WallMs;
				const FCounters Before = FCounters::Read(&Gpu);
				for (int32 Sample = 1; Sample <= DragSamples; ++Sample)
				{
					FCharacterTattooBuilderCompositeRequest Request = MakeRequest(Sample);
					FCharacterTattooBuilderCompositeStats Stats;
					const double T0 = FPlatformTime::Seconds();
					SubmitAndWait(Gpu, MoveTemp(Request), &Stats);
					WallMs.Add((FPlatformTime::Seconds() - T0) * 1000.0);
					GpuMs.Add(Stats.GpuMs);
					RtMs.Add(Stats.RenderThreadMs);
				}
				const FCounters Delta = FCounters::Read(&Gpu) - Before;
				const FCharacterTattooBuilderGPUCompositor::FCacheStats Cache = Gpu.GetCacheStats();
				StampCsv += FString::Printf(TEXT("%s,%d,%d,%d,%.4f,%.4f,%.4f,%lld,%d\n"), StampMode, Resolution, Mesh.NumTriangles(), DragSamples, GpuMs.Mean(), RtMs.Mean(),
					WallMs.Mean(), Delta.PoolCount, Cache.StampBuffers);
			}
		}
		if (!FFileHelper::SaveStringToFile(StampCsv, *FPaths::Combine(Dir, TEXT("internals_stamp_drag.csv"))))
		{
			AddError(TEXT("Failed to write internals_stamp_drag.csv."));
			return false;
		}
	}
	return true;
}

#endif
