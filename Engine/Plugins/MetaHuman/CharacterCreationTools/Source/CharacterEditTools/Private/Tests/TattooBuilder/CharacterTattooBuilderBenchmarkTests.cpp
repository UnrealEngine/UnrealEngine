// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Sort.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestGates.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestUtils.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "DynamicRHI.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"

namespace UE::CharacterEditTools::Tattoo::Benchmark
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	/** Warm samples per configuration (median + p95), after one cold sample. */
	static constexpr int32 NumWarmSamples = 10;
	/** Realtime budgets: 2K Face + Body after a committed edit, and the drag frame budget (30 fps). */
	static constexpr double CommitBudgetMs = 100.0;
	static constexpr double DragBudgetMs = 1000.0 / 30.0;
	/** Decision rule: the GPU wins when it is at least this factor faster than the CPU. */
	static constexpr double GpuWinFactor = 1.5;

	struct FSeries
	{
		TArray<double> Values;

		void Add(double InValue)
		{
			if (InValue >= 0.0)
			{
				Values.Add(InValue);
			}
		}
		double Median() const
		{
			if (Values.IsEmpty())
			{
				return -1.0;
			}
			TArray<double> Sorted = Values;
			Algo::Sort(Sorted);
			const int32 Mid = Sorted.Num() / 2;
			return (Sorted.Num() % 2) ? Sorted[Mid] : 0.5 * (Sorted[Mid - 1] + Sorted[Mid]);
		}
		double P95() const
		{
			if (Values.IsEmpty())
			{
				return -1.0;
			}
			TArray<double> Sorted = Values;
			Algo::Sort(Sorted);
			return Sorted[FMath::Clamp(FMath::CeilToInt32(0.95 * Sorted.Num()) - 1, 0, Sorted.Num() - 1)];
		}
		double Min() const
		{
			return Values.IsEmpty() ? -1.0 : FMath::Min(Values);
		}
		double Max() const
		{
			return Values.IsEmpty() ? -1.0 : FMath::Max(Values);
		}
	};

	/** Row key: backend, surface, resolution, layers, operation, phase. */
	struct FRow
	{
		FString Backend;
		FString Surface;
		int32 Resolution = 0;
		int32 Layers = 0;
		FString Operation;
		FString Phase;
		FString Source;
		FSeries Series;
	};

	struct FResults
	{
		TArray<FRow> Rows;

		FRow& Get(const FString& InBackend, const FString& InSurface, int32 InResolution, int32 InLayers, const FString& InOperation, const FString& InPhase, const FString& InSource)
		{
			for (FRow& Row : Rows)
			{
				if (Row.Backend == InBackend && Row.Surface == InSurface && Row.Resolution == InResolution && Row.Layers == InLayers && Row.Operation == InOperation && Row.Phase == InPhase)
				{
					return Row;
				}
			}
			FRow& Row = Rows.AddDefaulted_GetRef();
			Row.Backend = InBackend;
			Row.Surface = InSurface;
			Row.Resolution = InResolution;
			Row.Layers = InLayers;
			Row.Operation = InOperation;
			Row.Phase = InPhase;
			Row.Source = InSource;
			return Row;
		}

		const FRow* Find(const FString& InBackend, const FString& InSurface, int32 InResolution, int32 InLayers, const FString& InOperation, const FString& InPhase) const
		{
			for (const FRow& Row : Rows)
			{
				if (Row.Backend == InBackend && Row.Surface == InSurface && Row.Resolution == InResolution && Row.Layers == InLayers && Row.Operation == InOperation && Row.Phase == InPhase)
				{
					return &Row;
				}
			}
			return nullptr;
		}

		double Median(const FString& InBackend, const FString& InSurface, int32 InResolution, int32 InLayers, const FString& InOperation, const FString& InPhase = TEXT("warm")) const
		{
			const FRow* Row = Find(InBackend, InSurface, InResolution, InLayers, InOperation, InPhase);
			return Row ? Row->Series.Median() : -1.0;
		}
	};

	/**
	 * Synthetic body-like transfer: 16 islands of 40 x 40 quads (51,200 triangles) laid out with gaps in TattooUV and moved,
	 * scaled and slightly warped in mesh UV (gutters matter, many small triangles like a real body mesh).
	 */
	static TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> MakeBodyLikeTransfer()
	{
		constexpr int32 IslandsPerSide = 4;
		constexpr int32 QuadsPerIsland = 40;
		constexpr float Gap = 0.01f;
		const int32 Slots[IslandsPerSide * IslandsPerSide] = { 5, 12, 0, 9, 14, 3, 7, 10, 1, 15, 6, 11, 2, 8, 13, 4 };
		TArray<FVector2f> Source;
		TArray<FVector2f> Target;
		const float Cell = 1.0f / IslandsPerSide;
		for (int32 Island = 0; Island < IslandsPerSide * IslandsPerSide; ++Island)
		{
			const FVector2f SourceMin(Cell * (Island % IslandsPerSide) + Gap, Cell * (Island / IslandsPerSide) + Gap);
			const FVector2f TargetMin(Cell * (Slots[Island] % IslandsPerSide) + Gap, Cell * (Slots[Island] / IslandsPerSide) + Gap);
			const float SourceSpan = Cell - 2.0f * Gap;
			const float TargetSpan = (Cell - 2.0f * Gap) * 0.9f;
			auto SourceAt = [&](int32 InI, int32 InJ)
			{
				return SourceMin + FVector2f(InI, InJ) * (SourceSpan / QuadsPerIsland);
			};
			auto TargetAt = [&](int32 InI, int32 InJ)
			{
				const FVector2f T(static_cast<float>(InI) / QuadsPerIsland, static_cast<float>(InJ) / QuadsPerIsland);
				const FVector2f Warp(0.02f * FMath::Sin(6.2831853f * T.Y), 0.02f * FMath::Sin(6.2831853f * T.X));
				return TargetMin + (T * 0.96f + FVector2f(0.02f, 0.02f) + Warp * T * (FVector2f(1.0f, 1.0f) - T)) * TargetSpan;
			};
			for (int32 J = 0; J < QuadsPerIsland; ++J)
			{
				for (int32 I = 0; I < QuadsPerIsland; ++I)
				{
					const int32 Corners[6][2] = { { I, J }, { I + 1, J }, { I + 1, J + 1 }, { I, J }, { I + 1, J + 1 }, { I, J + 1 } };
					for (const int32* Corner : Corners)
					{
						Source.Add(SourceAt(Corner[0], Corner[1]));
						Target.Add(TargetAt(Corner[0], Corner[1]));
					}
				}
			}
		}
		return FCharacterTattooBuilderUVTransferBuffers::Create(TEXT("BenchmarkBodyLike"), MoveTemp(Source), MoveTemp(Target));
	}

	static FString Fmt(double InValue)
	{
		return InValue < 0.0 ? FString(TEXT("n/a")) : FString::Printf(TEXT("%.2f"), InValue);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkCompositeTest, "CharacterCreationTools.TattooBuilder.Benchmark.Composite",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderBenchmarkCompositeTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Benchmark;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable())
	{
		// A visible skip on an unsupported platform, a failure on a real RHI (the composite benchmark needs the CPU and GPU backends).
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("A5 (composite CPU vs GPU)"));
	}

	const UE::CharacterEditTools::Tattoo::Tests::FScopedEndOfPipeGpuTimestamps EndOfPipeTimestamps;

	// Artwork: 8 seeded 256 px textures (a typical tattoo preset is 512-1K; the composite cost scales with the covered pixels).
	constexpr int32 ArtworkSize = 256;
	const TSharedRef<FCharacterTattooBuilderInMemoryArtworkReader> Reader = MakeShared<FCharacterTattooBuilderInMemoryArtworkReader>();
	TArray<TStrongObjectPtr<UTexture2D>> Artworks;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const TArray<FColor> Pixels = MakePatternPixels(500 + Index, ArtworkSize);
		UTexture2D* Texture = MakeTexture(Pixels, ArtworkSize);
		Reader->Add(Texture, MakeImage(Pixels, ArtworkSize));
		Artworks.Emplace(Texture);
	}
	FlushRenderingCommands();

	struct FSurfaceCase
	{
		FString Name;
		TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer;
	};
	TArray<FSurfaceCase> Surfaces;
	Surfaces.Add({ TEXT("Face"), nullptr });
	Surfaces.Add({ TEXT("Body"), MakeBodyLikeTransfer() });
	for (const FSurfaceCase& Surface : Surfaces)
	{
		AddInfo(FString::Printf(TEXT("Surface %s: %d transfer triangles"), *Surface.Name, Surface.Transfer ? Surface.Transfer->GetNumTriangles() : 0));
	}

	const int32 Resolutions[] = { 1024, 2048, 4096 };
	const int32 LayerCounts[] = { 1, 10, 50 };

	auto MakeLayers = [&Artworks](int32 InNumLayers)
	{
		FRandomStream Random(7000 + InNumLayers);
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		for (int32 Index = 0; Index < InNumLayers; ++Index)
		{
			Layers.Add(MakeCompositeLayer(Artworks[Random.RandRange(0, Artworks.Num() - 1)].Get(), Random.FRandRange(0.3f, 1.0f),
				FVector2f(Random.FRandRange(0.15f, 0.85f), Random.FRandRange(0.15f, 0.85f)),
				FVector2f(Random.FRandRange(0.1f, 0.35f), Random.FRandRange(0.1f, 0.35f)), Random.FRandRange(-180.0f, 180.0f)));
		}
		return Layers;
	};

	FResults Results;
	int64 Revision = 1;
	const double BenchmarkStart = FPlatformTime::Seconds();

	for (const int32 Resolution : Resolutions)
	{
		const int32 Gutter = FMath::Clamp(Resolution / 256, 0, 16);
		TMap<FString, TUniquePtr<FTargets>> Targets;
		for (const FSurfaceCase& Surface : Surfaces)
		{
			Targets.Add(Surface.Name, MakeUnique<FTargets>(Resolution));
		}

		for (const FString& BackendName : { FString(TEXT("CPU")), FString(TEXT("GPU")) })
		{
			const bool bGpu = BackendName == TEXT("GPU");
			const FString Source = bGpu ? TEXT("GPU timestamps (RQT_AbsoluteTime, bottom of pipe)") : TEXT("CPU wall (FPlatformTime, ParallelFor)");
			for (const FSurfaceCase& Surface : Surfaces)
			{
				for (const int32 NumLayers : LayerCounts)
				{
					const TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeLayers(NumLayers);
					// A fresh compositor per configuration: the first sample is cold (artwork decode / coverage maps / PSOs).
					TSharedPtr<FCharacterTattooBuilderCPUCompositor> Cpu;
					TSharedPtr<FCharacterTattooBuilderGPUCompositor> Gpu;
					ICharacterTattooBuilderCompositor* Compositor = nullptr;
					if (bGpu)
					{
						Gpu = MakeShared<FCharacterTattooBuilderGPUCompositor>();
						Gpu->SetCollectStageTimings(true);
						Compositor = Gpu.Get();
					}
					else
					{
						Cpu = MakeShared<FCharacterTattooBuilderCPUCompositor>(Reader);
						Compositor = Cpu.Get();
					}

					for (int32 Sample = 0; Sample <= NumWarmSamples; ++Sample)
					{
						const FString Phase = Sample == 0 ? TEXT("cold") : TEXT("warm");
						FCharacterTattooBuilderCompositeRequest Request;
						Request.Revision = Revision++;
						Request.Surfaces.Add(MakeSurfaceRequest(*Surface.Name, Resolution, Layers, *Targets[Surface.Name], Surface.Transfer, Gutter));
						// Every sample is a full recomposite: a new target generation keeps the GPU backend from skipping the unchanged request.
						Request.Surfaces.Last().TargetGeneration = static_cast<uint64>(Request.Revision);
						FCharacterTattooBuilderCompositeStats Stats;
						if (!SubmitAndWait(*Compositor, MoveTemp(Request), &Stats))
						{
							AddError(FString::Printf(TEXT("%s %s %d %d layers: the composite did not complete."), *BackendName, *Surface.Name, Resolution, NumLayers));
							return false;
						}
						const FCharacterTattooBuilderStageTimings& Stage = bGpu ? Gpu->GetLastStageTimings() : Cpu->GetLastStageTimings();
						auto Record = [&](const TCHAR* InOperation, double InValue, const FString& InSource)
						{
							Results.Get(BackendName, Surface.Name, Resolution, NumLayers, InOperation, Phase, InSource).Series.Add(InValue);
						};
						Record(TEXT("composite"), Stage.CompositeMs >= 0.0 && Stage.ResolveMs >= 0.0 ? Stage.CompositeMs + Stage.ResolveMs : -1.0, Source);
						if (Surface.Transfer)
						{
							Record(TEXT("dilation"), Stage.PadMs, Source);
							Record(TEXT("transfer"), Stage.TransferMs, Source);
							if (Sample == 0)
							{
								Record(TEXT("dilation_build"), Stage.CoverageBuildMs, Source);
							}
						}
						Record(bGpu ? TEXT("gpu_total") : TEXT("cpu_compute"), Stage.TotalMs, Source);
						if (bGpu)
						{
							Record(TEXT("gpu_wall"), Stage.GpuWallMs, TEXT("render thread wall: idle GPU -> graph -> submit and block until idle"));
						}
						if (!bGpu)
						{
							Record(TEXT("upload"), Stage.UploadMs, TEXT("render thread wall"));
						}
						Record(TEXT("game_thread"), Stats.GameThreadMs, TEXT("game thread wall (Submit)"));
						Record(TEXT("render_thread"), Stats.RenderThreadMs, TEXT("render thread wall"));
						Record(TEXT("end_to_end"), Stats.EndToEndMs, TEXT("submit -> OnDone on the game thread (Flush)"));
					}
				}
			}

			// Coverage build (raster + gutter dilation of both pixel-id maps), cold every time: the per-body cost on open/body change.
			for (const FSurfaceCase& Surface : Surfaces)
			{
				if (!Surface.Transfer)
				{
					continue;
				}
				TSharedPtr<FCharacterTattooBuilderCPUCompositor> Cpu;
				TSharedPtr<FCharacterTattooBuilderGPUCompositor> Gpu;
				if (bGpu)
				{
					Gpu = MakeShared<FCharacterTattooBuilderGPUCompositor>();
					Gpu->SetCollectStageTimings(true);
				}
				else
				{
					Cpu = MakeShared<FCharacterTattooBuilderCPUCompositor>(Reader);
				}
				const TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeLayers(1);
				for (int32 Sample = 0; Sample < NumWarmSamples; ++Sample)
				{
					if (Gpu)
					{
						Gpu->ResetCaches();
					}
					else
					{
						Cpu->ResetCaches();
					}
					FCharacterTattooBuilderCompositeRequest Request;
					Request.Revision = Revision++;
					Request.Surfaces.Add(MakeSurfaceRequest(*Surface.Name, Resolution, Layers, *Targets[Surface.Name], Surface.Transfer, Gutter));
					ICharacterTattooBuilderCompositor& Compositor = Gpu ? static_cast<ICharacterTattooBuilderCompositor&>(*Gpu) : *Cpu;
					SubmitAndWait(Compositor, MoveTemp(Request));
					const FCharacterTattooBuilderStageTimings& Stage = Gpu ? Gpu->GetLastStageTimings() : Cpu->GetLastStageTimings();
					Results.Get(BackendName, Surface.Name, Resolution, 0, TEXT("dilation_build"), TEXT("cold"), Source).Series.Add(Stage.CoverageBuildMs);
				}
			}

			// A committed edit as the tool submits it: Face + Body in one request.
			if (Surfaces.Num() >= 2)
			{
				const int32 NumLayers = 50;
				const TArray<FCharacterTattooBuilderCompositeLayer> Layers = MakeLayers(NumLayers);
				TArray<FCharacterTattooBuilderCompositeLayer> FaceLayers;
				FaceLayers.Append(Layers.GetData(), NumLayers / 2);
				TArray<FCharacterTattooBuilderCompositeLayer> BodyLayers;
				BodyLayers.Append(Layers.GetData() + NumLayers / 2, NumLayers - NumLayers / 2);
				TSharedPtr<ICharacterTattooBuilderCompositor> Compositor;
				TSharedPtr<FCharacterTattooBuilderGPUCompositor> CommitGpu;
				if (bGpu)
				{
					CommitGpu = MakeShared<FCharacterTattooBuilderGPUCompositor>();
					CommitGpu->SetCollectStageTimings(true);
					Compositor = CommitGpu;
				}
				else
				{
					Compositor = MakeShared<FCharacterTattooBuilderCPUCompositor>(Reader);
				}
				for (int32 Sample = 0; Sample <= NumWarmSamples; ++Sample)
				{
					FCharacterTattooBuilderCompositeRequest Request;
					Request.Revision = Revision++;
					Request.Surfaces.Add(MakeSurfaceRequest(*Surfaces[0].Name, Resolution, FaceLayers, *Targets[Surfaces[0].Name], nullptr, Gutter));
					Request.Surfaces.Add(MakeSurfaceRequest(*Surfaces[1].Name, Resolution, BodyLayers, *Targets[Surfaces[1].Name], Surfaces[1].Transfer, Gutter));
					// Force full recomposites so repeated samples measure the committed-edit workload, not skipped unchanged requests.
					for (FCharacterTattooBuilderSurfaceRequest& SurfaceRequest : Request.Surfaces)
					{
						SurfaceRequest.TargetGeneration = static_cast<uint64>(Request.Revision);
					}
					FCharacterTattooBuilderCompositeStats Stats;
					if (!SubmitAndWait(*Compositor, MoveTemp(Request), &Stats) || !Stats.bSucceeded)
					{
						AddError(FString::Printf(TEXT("%s Face+Body %d %d layers: committed-edit composite did not succeed."), *BackendName, Resolution, NumLayers));
						return false;
					}
					const FString Phase = Sample == 0 ? TEXT("cold") : TEXT("warm");
					Results.Get(BackendName, TEXT("Face+Body"), Resolution, NumLayers, TEXT("end_to_end"), Phase, TEXT("submit -> OnDone on the game thread (Flush)")).Series.Add(Stats.EndToEndMs);
					Results.Get(BackendName, TEXT("Face+Body"), Resolution, NumLayers, TEXT("game_thread"), Phase, TEXT("game thread wall (Submit)")).Series.Add(Stats.GameThreadMs);
					if (bGpu)
					{
						Results.Get(BackendName, TEXT("Face+Body"), Resolution, NumLayers, TEXT("gpu_total"), Phase, Source).Series.Add(Stats.GpuMs);
						Results.Get(BackendName, TEXT("Face+Body"), Resolution, NumLayers, TEXT("gpu_wall"), Phase,
							TEXT("render thread wall: idle GPU -> graph -> submit and block until idle")).Series.Add(CommitGpu->GetLastStageTimings().GpuWallMs);
					}
				}
			}
		}
	}

	// CSV (one row per backend/surface/resolution/layers/operation/phase).
	FString Csv = TEXT("backend,surface,resolution,layers,operation,phase,samples,median_ms,p95_ms,min_ms,max_ms,timing\n");
	for (const FRow& Row : Results.Rows)
	{
		Csv += FString::Printf(TEXT("%s,%s,%d,%d,%s,%s,%d,%.3f,%.3f,%.3f,%.3f,\"%s\"\n"), *Row.Backend, *Row.Surface, Row.Resolution, Row.Layers, *Row.Operation, *Row.Phase,
			Row.Series.Values.Num(), Row.Series.Median(), Row.Series.P95(), Row.Series.Min(), Row.Series.Max(), *Row.Source);
	}

	// Markdown summary with the verdict per operation (decision rule: GPU when >= 1.5x faster or when only it meets the budget).
	const FString Cpu = TEXT("CPU");
	const FString Gpu = TEXT("GPU");
	FString Md;
	Md += TEXT("# Tattoo builder compositor benchmark (S1-T2)\n\n");
	Md += FString::Printf(TEXT("- Date: %s\n- GPU: %s (RHI %s)\n- CPU: %s, %d logical cores\n- Samples: 1 cold + %d warm per configuration; median and p95 (nearest rank) of the warm samples.\n"),
		*FDateTime::Now().ToIso8601(), *GRHIAdapterName, GDynamicRHI ? GDynamicRHI->GetName() : TEXT("?"), *FPlatformMisc::GetCPUBrand().TrimStartAndEnd(),
		FPlatformMisc::NumberOfCoresIncludingHyperthreads(), NumWarmSamples);
	Md += TEXT("- GPU stage times: RQT_AbsoluteTime timestamps between the stages of one RDG graph (r.Vulkan.TimestampQueryStage=1). CPU stage times: wall clock around each ParallelFor stage on the game thread.\n");
	Md += TEXT("- composite = clear + accumulate + resolve; dilation = gutter padding per edit (gather through the cached dilated pixel-id maps, source + target); dilation_build = coverage raster + gutter dilation of both maps (once per body/resolution, cached); transfer = TattooUV -> UV0 triangle raster; end_to_end = Submit -> OnDone on the game thread (the GPU path includes the GPU wait in Flush; the CPU path includes the upload).\n");
	Md += FString::Printf(TEXT("- Body = synthetic body-like transfer (%d triangles, 16 islands, gutter = resolution / 256).\n\n"),
		Surfaces[1].Transfer->GetNumTriangles());

	Md += TEXT("## Medians (warm, ms): CPU / GPU\n\n| Surface | Res | Layers | composite | dilation | transfer | end_to_end | CPU compute | GPU timestamps | GPU wall |\n|---|---|---|---|---|---|---|---|---|---|\n");
	for (const FSurfaceCase& Surface : Surfaces)
	{
		for (const int32 Resolution : Resolutions)
		{
			for (const int32 NumLayers : LayerCounts)
			{
				auto Pair = [&](const TCHAR* InOperation)
				{
					const double C = Results.Median(Cpu, Surface.Name, Resolution, NumLayers, InOperation);
					const double G = Results.Median(Gpu, Surface.Name, Resolution, NumLayers, InOperation);
					return C < 0.0 && G < 0.0 ? FString(TEXT("-")) : FString::Printf(TEXT("%s / %s"), *Fmt(C), *Fmt(G));
				};
				Md += FString::Printf(TEXT("| %s | %d | %d | %s | %s | %s | %s | %s | %s | %s |\n"), *Surface.Name, Resolution, NumLayers, *Pair(TEXT("composite")), *Pair(TEXT("dilation")),
					*Pair(TEXT("transfer")), *Pair(TEXT("end_to_end")), *Fmt(Results.Median(Cpu, Surface.Name, Resolution, NumLayers, TEXT("cpu_compute"))),
					*Fmt(Results.Median(Gpu, Surface.Name, Resolution, NumLayers, TEXT("gpu_total"))), *Fmt(Results.Median(Gpu, Surface.Name, Resolution, NumLayers, TEXT("gpu_wall"))));
			}
		}
	}

	Md += TEXT("\n## Dilation build (cold, both pixel-id maps, ms median of 10)\n\n| Surface | Res | CPU | GPU |\n|---|---|---|---|\n");
	for (const FSurfaceCase& Surface : Surfaces)
	{
		if (Surface.Transfer)
		{
			for (const int32 Resolution : Resolutions)
			{
				Md += FString::Printf(TEXT("| %s | %d | %s | %s |\n"), *Surface.Name, Resolution, *Fmt(Results.Median(Cpu, Surface.Name, Resolution, 0, TEXT("dilation_build"), TEXT("cold"))),
					*Fmt(Results.Median(Gpu, Surface.Name, Resolution, 0, TEXT("dilation_build"), TEXT("cold"))));
			}
		}
	}

	Md += TEXT("\n## Committed edit, Face + Body in one request, 50 layers (ms, warm median / p95)\n\n| Res | CPU end_to_end | CPU game thread | GPU end_to_end | GPU game thread | GPU time |\n|---|---|---|---|---|---|\n");
	for (const int32 Resolution : Resolutions)
	{
		auto MP = [&](const FString& InBackend, const TCHAR* InOperation)
		{
			const FRow* Row = Results.Find(InBackend, TEXT("Face+Body"), Resolution, 50, InOperation, TEXT("warm"));
			return Row ? FString::Printf(TEXT("%s / %s"), *Fmt(Row->Series.Median()), *Fmt(Row->Series.P95())) : FString(TEXT("-"));
		};
		Md += FString::Printf(TEXT("| %d | %s | %s | %s | %s | %s |\n"), Resolution, *MP(Cpu, TEXT("end_to_end")), *MP(Cpu, TEXT("game_thread")), *MP(Gpu, TEXT("end_to_end")),
			*MP(Gpu, TEXT("game_thread")), *MP(Gpu, TEXT("gpu_total")));
	}

	// Verdicts at 2K, 50 layers (the realtime target).
	Md += TEXT("\n## Verdict per operation (2K, 50 layers, Body for the transfer operations; Plan §4.2 rule)\n\n| Operation | CPU (ms) | GPU (ms) | CPU / GPU | Winner |\n|---|---|---|---|---|\n");
	auto Verdict = [&](const TCHAR* InLabel, double InCpu, double InGpu, double InBudget)
	{
		FString Winner = TEXT("n/a");
		if (InCpu >= 0.0 && InGpu >= 0.0)
		{
			const bool bGpuFaster = InGpu * GpuWinFactor <= InCpu;
			const bool bOnlyGpuMeetsBudget = InBudget > 0.0 && InGpu <= InBudget && InCpu > InBudget;
			Winner = bGpuFaster || bOnlyGpuMeetsBudget ? TEXT("GPU") : TEXT("CPU (within 1.5x)");
		}
		Md += FString::Printf(TEXT("| %s | %s | %s | %s | %s |\n"), InLabel, *Fmt(InCpu), *Fmt(InGpu), InGpu > 0.0 && InCpu >= 0.0 ? *FString::Printf(TEXT("%.1fx"), InCpu / InGpu) : TEXT("-"), *Winner);
	};
	Verdict(TEXT("Layer composite (Face)"), Results.Median(Cpu, TEXT("Face"), 2048, 50, TEXT("composite")), Results.Median(Gpu, TEXT("Face"), 2048, 50, TEXT("composite")), DragBudgetMs);
	Verdict(TEXT("Layer composite (Body, TattooUV)"), Results.Median(Cpu, TEXT("Body"), 2048, 50, TEXT("composite")), Results.Median(Gpu, TEXT("Body"), 2048, 50, TEXT("composite")), DragBudgetMs);
	Verdict(TEXT("Gutter padding per edit"), Results.Median(Cpu, TEXT("Body"), 2048, 50, TEXT("dilation")), Results.Median(Gpu, TEXT("Body"), 2048, 50, TEXT("dilation")), DragBudgetMs);
	Verdict(TEXT("Gutter build (per body, cold)"), Results.Median(Cpu, TEXT("Body"), 2048, 0, TEXT("dilation_build"), TEXT("cold")),
		Results.Median(Gpu, TEXT("Body"), 2048, 0, TEXT("dilation_build"), TEXT("cold")), 1000.0);
	Verdict(TEXT("UV transfer"), Results.Median(Cpu, TEXT("Body"), 2048, 50, TEXT("transfer")), Results.Median(Gpu, TEXT("Body"), 2048, 50, TEXT("transfer")), DragBudgetMs);
	const double CpuCommit = Results.Median(Cpu, TEXT("Face+Body"), 2048, 50, TEXT("end_to_end"));
	const double GpuCommit = Results.Median(Gpu, TEXT("Face+Body"), 2048, 50, TEXT("end_to_end"));
	const double GpuFrame = Results.Median(Gpu, TEXT("Face+Body"), 2048, 50, TEXT("gpu_total"));
	const double GpuGameThread = Results.Median(Gpu, TEXT("Face+Body"), 2048, 50, TEXT("game_thread"));
	Verdict(TEXT("Committed edit end to end (Face + Body)"), CpuCommit, GpuCommit, CommitBudgetMs);

	Md += FString::Printf(TEXT("\n## Realtime budget at 2K (Plan §4: committed edit <= %.0f ms, drag >= 30 fps)\n\n"), CommitBudgetMs);
	Md += FString::Printf(TEXT("- GPU committed edit (Face + Body, 50 layers): %s ms end to end (median) -> %s.\n"), *Fmt(GpuCommit), GpuCommit >= 0.0 && GpuCommit <= CommitBudgetMs ? TEXT("fits") : TEXT("does NOT fit"));
	Md += FString::Printf(TEXT("- GPU full-recomposite cost per update (Face + Body, 50 layers; not an incremental dirty-rect drag measurement): %s ms GPU, %s ms game thread. Compare with the %.1f ms frame budget only as a full-recompute upper bound.\n"),
		*Fmt(GpuFrame), *Fmt(GpuGameThread), DragBudgetMs);
	Md += FString::Printf(TEXT("- CPU committed edit: %s ms end to end, all of it on the game thread or render thread -> %s.\n"), *Fmt(CpuCommit),
		CpuCommit >= 0.0 && CpuCommit <= CommitBudgetMs ? TEXT("fits") : TEXT("does NOT fit"));
	// Cross-check of the GPU timestamps against the timestamp-free GPU wall time: the difference should be a small constant
	// (submit + block overhead) whatever the workload.
	{
		FSeries Overhead;
		for (const FRow& Row : Results.Rows)
		{
			if (Row.Backend == Gpu && Row.Operation == TEXT("gpu_wall") && Row.Phase == TEXT("warm"))
			{
				const double Timestamps = Results.Median(Gpu, Row.Surface, Row.Resolution, Row.Layers, TEXT("gpu_total"));
				if (Timestamps >= 0.0)
				{
					Overhead.Values.Add(Row.Series.Median() - Timestamps);
				}
			}
		}
		const FString OverheadMin = Overhead.Values.IsEmpty() ? FString(TEXT("n/a")) : FString::Printf(TEXT("%.2f"), Overhead.Min());
		const FString OverheadMedian = Overhead.Values.IsEmpty() ? FString(TEXT("n/a")) : FString::Printf(TEXT("%.2f"), Overhead.Median());
		const FString OverheadMax = Overhead.Values.IsEmpty() ? FString(TEXT("n/a")) : FString::Printf(TEXT("%.2f"), Overhead.Max());
		Md += FString::Printf(TEXT("\n## GPU timestamp check\n\nGPU wall - GPU timestamps over the %d GPU configurations: min %s, median %s, max %s ms (submit + block-until-idle overhead; "
			"a constant offset means the timestamps track the work). Timestamp scale applied: %s (CharacterEditTools.TattooBuilder.GpuTimestampScale; see the Vulkan note in report.md).\n"),
			Overhead.Values.Num(), *OverheadMin, *OverheadMedian, *OverheadMax,
			RHIGetInterfaceType() == ERHIInterfaceType::Vulkan ? *FString::Printf(TEXT("%.3f (Vulkan auto)"), 1.0e9 * FPlatformTime::GetSecondsPerCycle64()) : TEXT("1"));
	}
	Md += FString::Printf(TEXT("\nTotal benchmark time: %.1f s.\n"), FPlatformTime::Seconds() - BenchmarkStart);

	const FString SavedDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TattooBuilder"), TEXT("Benchmarks"));
	IFileManager::Get().MakeDirectory(*SavedDir, true);
	const FString ArtifactDir = GetArtifactDir();
	for (const FString& Dir : { SavedDir, ArtifactDir })
	{
		if (!FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(Dir, TEXT("composite.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			|| !FFileHelper::SaveStringToFile(Md, *FPaths::Combine(Dir, TEXT("composite.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			AddError(FString::Printf(TEXT("Failed to write composite benchmark artifacts to %s."), *Dir));
			return false;
		}
	}
	AddInfo(FString::Printf(TEXT("Benchmark written to %s and %s (composite.csv, composite.md)."), *SavedDir, *ArtifactDir));
	AddInfo(FString::Printf(TEXT("A5: GPU 2K/50 committed edit Face+Body %.2f ms end to end (budget %.0f), full-recomposite GPU update %.2f ms (frame budget %.1f; not a dirty-rect drag measurement)."),
		GpuCommit, CommitBudgetMs, GpuFrame, DragBudgetMs));

	// The GPU committed edit at 2K / 50 layers: measured (asserted), within the wall-clock budget (warn-only without -TattooPerfGate).
	TestTrue(TEXT("A5: the GPU committed edit at 2K with 50 layers is measured"), GpuCommit >= 0.0);
	UE::CharacterEditTools::Tattoo::Tests::CheckTattooPerfBudget(*this, FString::Printf(TEXT("A5: GPU committed edit at 2K with 50 layers (Face + Body) <= %.0f ms end to end (got %.2f ms)"),
		CommitBudgetMs, GpuCommit), GpuCommit <= CommitBudgetMs);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
