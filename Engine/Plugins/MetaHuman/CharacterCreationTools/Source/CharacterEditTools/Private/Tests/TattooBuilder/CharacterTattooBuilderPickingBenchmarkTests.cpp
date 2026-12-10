// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Algo/Sort.h"
#include "CharacterTattooBuilderTestGates.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationCommon.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderCPUPicker.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderGPUPicker.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderPosedPositions.h"

/**
 * The GPU picking backend against the CPU reference (Picking.CpuVsGpu) and the benchmark rows "Picking on posed skin" and
 * "Posed positions for anchors" (Benchmark.Picking -> picking.csv / picking.md with a winner proposal; the default stays "CPU").
 * The CPU/GPU comparisons and benchmark use posed synthetic grids built by the test fixture. The two-bone grids provide deterministic
 * reference and animated poses, geometry, UVs, and render-vertex bindings without loading project content.
 */
namespace UE::CharacterEditTools::Tattoo::PickingBenchmark
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;

	/** Backend choice rule: interactive -> per-frame cost; GPU if the CPU costs more than this per frame. */
	static constexpr double CpuFrameBudgetMs = 2.0;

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
		double Percentile(double InFraction) const
		{
			if (Values.IsEmpty())
			{
				return -1.0;
			}
			TArray<double> Sorted = Values;
			Algo::Sort(Sorted);
			return Sorted[FMath::Clamp(FMath::CeilToInt32(InFraction * Sorted.Num()) - 1, 0, Sorted.Num() - 1)];
		}
		double Median() const { return Percentile(0.5); }
		double P95() const { return Percentile(0.95); }
	};

	FString Fmt(double InValue)
	{
		return InValue < 0.0 ? FString(TEXT("n/a")) : FString::Printf(TEXT("%.3f"), InValue);
	}

	/** One test-built posed grid in the scene. */
	struct FPosedGridSurface
	{
		FName Surface;
		FPosedGrid Grid;
	};

	bool MakePosedGrid(TNotNull<UWorld*> InWorld, FName InSurface, FPosedGridSurface& OutMesh, FString& OutError, int32 InCellsX, int32 InCellsY, float InCellCm)
	{
		OutMesh.Surface = InSurface;
		return MakePosedGridComponent(InWorld, OutMesh.Grid, OutError, InCellsX, InCellsY, InCellCm, false);
	}

	/** Frame InFrame of the synthetic bend (0 = reference pose). */
	void SetAnimatedPose(FPosedGridSurface& InMesh, int32 InFrame)
	{
		const float Angle = InFrame == 0 ? 0.0f : 25.0f * FMath::Sin(0.21f * InFrame);
		SetPosedGridBend(InMesh.Grid, FRotator(Angle, 0.0f, 0.4f * Angle));
	}

	FCharacterTattooBuilderPickSurface MakeSurface(const FPosedGridSurface& InMesh)
	{
		FCharacterTattooBuilderPickSurface Surface;
		Surface.Surface = InMesh.Surface;
		Surface.Data = TStrongObjectPtr<const UCharacterTattooBuilderSurfaceData>(InMesh.Grid.SurfaceData);
		Surface.Component = InMesh.Grid.Component;
		return Surface;
	}

	/** Hover-like rays at random posed triangles of the surfaces (from 40-80 cm along the triangle normal, jittered). */
	TArray<FRay> MakeHoverRays(FCharacterTattooBuilderCPUPicker& InPicker, TConstArrayView<const FPosedGridSurface*> InMeshes, int32 InCount, int32 InSeed)
	{
		FRandomStream Random(InSeed);
		TArray<FRay> Rays;
		int32 Guard = 0;
		while (Rays.Num() < InCount && ++Guard < InCount * 10)
		{
			const FPosedGridSurface& Mesh = *InMeshes[Random.RandHelper(InMeshes.Num())];
			const int32 Triangle = Random.RandHelper(Mesh.Grid.SurfaceData->GetNumTriangles());
			TStaticArray<FVector, 3> Corners;
			if (!InPicker.GetPosedTriangle(Mesh.Surface, Triangle, Corners))
			{
				continue;
			}
			const FVector Centroid = (Corners[0] + Corners[1] + Corners[2]) / 3.0;
			const FVector Normal = FVector::CrossProduct(Corners[1] - Corners[0], Corners[2] - Corners[0]).GetSafeNormal();
			if (Normal.IsNearlyZero())
			{
				continue;
			}
			const FVector Origin = Centroid + Normal * Random.FRandRange(40.0, 80.0) + Random.GetUnitVector() * 10.0;
			Rays.Add(FRay(Origin, (Centroid - Origin).GetSafeNormal(), true));
		}
		return Rays;
	}

	/** CPU vs GPU on InRays: share of the same (surface, triangle) over the rays either backend hits, and the worst position error. */
	struct FAgreement
	{
		int32 NumRays = 0;
		int32 NumCompared = 0;
		int32 NumSame = 0;
		double MaxPositionErrorCm = 0.0;
		int32 NumOverTolerance = 0;
		double Ratio() const { return NumCompared ? double(NumSame) / NumCompared : 1.0; }
	};

	FAgreement Compare(FCharacterTattooBuilderCPUPicker& InCpu, FCharacterTattooBuilderGPUPicker& InGpu, TConstArrayView<FRay> InRays)
	{
		FAgreement Agreement;
		Agreement.NumRays = InRays.Num();
		for (const FRay& Ray : InRays)
		{
			const FCharacterTattooBuilderSurfaceHit Cpu = InCpu.PickNow(Ray);
			const FCharacterTattooBuilderSurfaceHit Gpu = InGpu.PickNow(Ray);
			if (!Cpu.bHit && !Gpu.bHit)
			{
				continue;
			}
			++Agreement.NumCompared;
			if (Cpu.bHit && Gpu.bHit && Cpu.Surface == Gpu.Surface && Cpu.Triangle == Gpu.Triangle)
			{
				++Agreement.NumSame;
				const double Error = FVector::Distance(Cpu.WorldPosition, Gpu.WorldPosition);
				Agreement.MaxPositionErrorCm = FMath::Max(Agreement.MaxPositionErrorCm, Error);
				Agreement.NumOverTolerance += Error > 0.05 ? 1 : 0;
			}
		}
		return Agreement;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPickingCpuVsGpuTest, "CharacterCreationTools.TattooBuilder.Picking.CpuVsGpu",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderPickingCpuVsGpuTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::PickingBenchmark;

	// Never a silent pass: without the GPU picker this is an error.
	if (!TestTrue(TEXT("The GPU skin picker is available (renderer + CharacterTattooPick shaders)"), FCharacterTattooBuilderGPUPicker::IsAvailable()))
	{
		return false;
	}
	TestEqual(TEXT("Factory: GPU backend"), MakeTattooBuilderPicker(ECharacterTattooBuilderBackend::GPU)->GetBackend(), ECharacterTattooBuilderBackend::GPU);

	FTestWorldWrapper WorldWrapper;
	if (!TestTrue(TEXT("Test world"), WorldWrapper.CreateTestWorld(EWorldType::Editor)))
	{
		return false;
	}

	// 1. Posed 2-bone grid (synthetic, always present).
	{
		FPosedGrid Grid;
		FString Error;
		if (!TestTrue(FString::Printf(TEXT("MakePosedGridComponent (%s)"), *Error), MakePosedGridComponent(WorldWrapper.GetTestWorld(), Grid, Error, 24, 24, 0.8f)))
		{
			return false;
		}
		SetPosedGridBend(Grid, FRotator(35.0, 0.0, 10.0));
		FCharacterTattooBuilderPickSurface Surface;
		Surface.Surface = TEXT("Body");
		Surface.Data = TStrongObjectPtr<const UCharacterTattooBuilderSurfaceData>(Grid.SurfaceData);
		Surface.Component = Grid.Component;
		FCharacterTattooBuilderCPUPicker Cpu;
		FCharacterTattooBuilderGPUPicker Gpu;
		Cpu.SetSurfaces({ Surface });
		Gpu.SetSurfaces({ Surface });
		FRandomStream Random(99);
		TArray<FRay> Rays;
		for (int32 Index = 0; Index < 1000; ++Index)
		{
			const FVector Target(Random.FRandRange(-10.0, 10.0), Random.FRandRange(-10.0, 10.0), Random.FRandRange(-1.0, 4.0));
			const FVector Origin = Target + FVector(Random.FRandRange(-20.0, 20.0), Random.FRandRange(-20.0, 20.0), Random.FRandRange(20.0, 50.0));
			Rays.Add(FRay(Origin, (Target - Origin).GetSafeNormal(), true));
		}
		const FAgreement Agreement = Compare(Cpu, Gpu, Rays);
		AddInfo(FString::Printf(TEXT("Posed grid: %d rays, %d hit by either, %d same triangle (%.2f %%), max position error %.4f cm"), Agreement.NumRays,
			Agreement.NumCompared, Agreement.NumSame, 100.0 * Agreement.Ratio(), Agreement.MaxPositionErrorCm));
		TestTrue(TEXT("Posed grid: rays hit"), Agreement.NumCompared > 300);
		TestTrue(FString::Printf(TEXT("Posed grid: same triangle on >= 99 %% (%.2f %%)"), 100.0 * Agreement.Ratio()), Agreement.Ratio() >= 0.99);
		TestEqual(TEXT("Posed grid: positions within 0.05 cm on agreeing hits"), Agreement.NumOverTolerance, 0);
		const FCharacterTattooBuilderSurfaceHit Hit = Gpu.PickNow(FRay(FVector(-3.0, 0.3, 10.0), FVector(0, 0, -1), true));
		TestTrue(TEXT("GPU hit is posed"), Hit.bHit && Hit.bPosed);
		// Latest-result query: the first call has nothing finished; the result arrives within a few polls.
		uint64 ResultId = 0;
		FCharacterTattooBuilderSurfaceHit Latest;
		Gpu.SetSurfaces({ Surface });
		TestFalse(TEXT("Pick: nothing finished right after SetSurfaces"), Gpu.Pick(11, FRay(FVector(-3.0, 0.3, 10.0), FVector(0, 0, -1), true), Latest, ResultId));
		bool bArrived = false;
		const double PollStart = FPlatformTime::Seconds();
		while (!bArrived && FPlatformTime::Seconds() - PollStart < 2.0)
		{
			FlushRenderingCommands();
			Gpu.Tick();
			bArrived = Gpu.Pick(11, FRay(FVector(-3.0, 0.3, 10.0), FVector(0, 0, -1), true), Latest, ResultId) && ResultId == 11;
		}
		TestTrue(TEXT("Pick: async result completed before the deadline"), bArrived && Latest.bHit);
		ICharacterTattooBuilderPicker::FPosedPoint PosedPoint;
		TestTrue(TEXT("GPU GetPosedPoint (CPU posed positions)"), Gpu.GetPosedPoint({ TEXT("Body"), Hit.Triangle, Hit.Barycentric }, PosedPoint)
			&& PosedPoint.Position.Equals(Hit.WorldPosition, 0.05));

		// The interactive queries (PickLatestPose for hover/press/drop/UV drag, GetPosedPoint for the ghost, gizmo and
		// selection points, the latest-result Pick) never wait for the GPU: only PickNow (scripts, tests) counts as a blocking wait.
		const uint64 WaitsBefore = Gpu.GetNumBlockingGPUWaits();
		FCharacterTattooBuilderSurfaceHit LatestPose;
		TestTrue(TEXT("PickLatestPose answers on the published positions"), Gpu.PickLatestPose(FRay(FVector(-3.0, 0.3, 10.0), FVector(0, 0, -1), true), LatestPose));
		TestTrue(TEXT("PickLatestPose: same triangle as PickNow"), LatestPose.bHit && LatestPose.Surface == Hit.Surface && LatestPose.Triangle == Hit.Triangle
			&& LatestPose.WorldPosition.Equals(Hit.WorldPosition, 0.05));
		for (int32 Move = 0; Move < 200; ++Move)
		{
			const FRay MoveRay(FVector(-3.0 + Move * 0.02, 0.3, 10.0), FVector(0, 0, -1), true);
			FCharacterTattooBuilderSurfaceHit Unused;
			uint64 UnusedId = 0;
			Gpu.PickLatestPose(MoveRay, Unused);
			Gpu.Pick(100 + Move, MoveRay, Unused, UnusedId);
			Gpu.GetPosedPoint({ TEXT("Body"), Hit.Triangle, Hit.Barycentric }, PosedPoint);
			Gpu.Tick();
		}
		TestEqual(TEXT("No blocking GPU wait from 200 interactive moves (PickLatestPose + Pick + GetPosedPoint + Tick)"), Gpu.GetNumBlockingGPUWaits(), WaitsBefore);
		// A pose change reaches GetPosedPoint through Tick (no flush per query): the point moves within a bounded number of ticks.
		auto PosedSum = [&Gpu, &Grid]()
		{
			FVector Sum = FVector::ZeroVector;
			for (int32 Triangle = 0; Triangle < Grid.SurfaceData->GetNumTriangles(); Triangle += 7)
			{
				TStaticArray<FVector, 3> Corners;
				if (Gpu.GetPosedTriangle(TEXT("Body"), Triangle, Corners))
				{
					Sum += Corners[0] + Corners[1] + Corners[2];
				}
			}
			return Sum;
		};
		const FVector Before = PosedSum();
		SetPosedGridBend(Grid, FRotator(-20.0, 0.0, 5.0));
		bool bMoved = false;
		for (int32 Poll = 0; Poll < 400 && !bMoved; ++Poll)
		{
			Gpu.Tick();
			FPlatformProcess::Sleep(0.005f);
			bMoved = !PosedSum().Equals(Before, 1e-2);
		}
		TestTrue(TEXT("GetPosedPoint follows a pose change after Tick"), bMoved);
		TestEqual(TEXT("Following the pose change needed no blocking GPU wait"), Gpu.GetNumBlockingGPUWaits(), WaitsBefore);
		Grid.Component->UnregisterComponent();
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkPickingTest, "CharacterCreationTools.TattooBuilder.Benchmark.Picking",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderBenchmarkPickingTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::PickingBenchmark;

	const bool bGpu = FCharacterTattooBuilderGPUPicker::IsAvailable();
	if (!bGpu)
	{
		AddError(TEXT("The GPU skin picker is not available on this RHI: the §4.2 GPU picking rows are NOT measured."));
	}
	const UE::CharacterEditTools::Tattoo::Tests::FScopedEndOfPipeGpuTimestamps EndOfPipeTimestamps;
	const double BenchmarkStart = FPlatformTime::Seconds();

	FTestWorldWrapper WorldWrapper;
	if (!TestTrue(TEXT("Test world"), WorldWrapper.CreateTestWorld(EWorldType::Editor)))
	{
		return false;
	}

	FString Csv = TEXT("row,backend,character,surfaces,triangles,pose,rays_per_frame,phase,metric,median_ms,p95_ms,samples,gpu_positions,data\n");
	struct FVerdict
	{
		double CpuFrame = -1.0;
		double GpuFrame = -1.0;
		double CpuPose = -1.0;
		double GpuPose = -1.0;
		double Agreement = -1.0;
	};
	TArray<TPair<FString, FVerdict>> Verdicts;
	auto AddRow = [&Csv](const TCHAR* InRow, const TCHAR* InBackend, const FString& InCharacter, int32 InTriangles, const TCHAR* InPose, int32 InRays,
		const TCHAR* InPhase, const TCHAR* InMetric, const FSeries& InSeries, const FString& InGpuPositions, const FString& InData)
	{
		Csv += FString::Printf(TEXT("%s,%s,%s,Body+Face,%d,%s,%d,%s,%s,%s,%s,%d,%s,%s\n"), InRow, InBackend, *InCharacter, InTriangles, InPose, InRays, InPhase, InMetric,
			*Fmt(InSeries.Median()), *Fmt(InSeries.P95()), InSeries.Values.Num(), *InGpuPositions, *InData);
	};

	static constexpr int32 NumWarm = 100;
	static constexpr int32 NumFrames = 40;
	for (const TCHAR* Body : { TEXT("SyntheticGrid") })
	{
		FPosedGridSurface BodyMesh;
		FPosedGridSurface FaceMesh;
		FString Error;
		if (!MakePosedGrid(WorldWrapper.GetTestWorld(), TEXT("Body"), BodyMesh, Error, 24, 24, 0.8f)
			|| !MakePosedGrid(WorldWrapper.GetTestWorld(), TEXT("Face"), FaceMesh, Error, 16, 16, 0.6f))
		{
			AddError(FString::Printf(TEXT("Synthetic grid setup failed: %s"), *Error));
			return false;
		}
		const FString Character = Body;
		const int32 Triangles = BodyMesh.Grid.SurfaceData->GetNumTriangles() + FaceMesh.Grid.SurfaceData->GetNumTriangles();
		const FString DataSource = TEXT("synthetic grid");
		const FPosedGridSurface* Meshes[] = { &BodyMesh, &FaceMesh };
		FVerdict& Verdict = Verdicts.Emplace_GetRef(Character, FVerdict()).Value;
		bool bMeasuredCharacter = false;

		FCharacterTattooBuilderCPUPicker Cpu;
		Cpu.SetSurfaces({ MakeSurface(BodyMesh), MakeSurface(FaceMesh) });
		const TUniquePtr<FCharacterTattooBuilderGPUPicker> Gpu = bGpu ? MakeUnique<FCharacterTattooBuilderGPUPicker>() : nullptr;
		if (Gpu)
		{
			Gpu->SetSurfaces({ MakeSurface(BodyMesh), MakeSurface(FaceMesh) });
		}

		for (const TCHAR* Pose : { TEXT("reference"), TEXT("animated") })
		{
			const bool bAnimated = FCString::Strcmp(Pose, TEXT("animated")) == 0;
			UE_LOGF(LogTemp, Display, "Benchmark.Picking: %ls %ls start (%.1f s)", Body, Pose, FPlatformTime::Seconds() - BenchmarkStart);
			SetAnimatedPose(BodyMesh, bAnimated ? 1 : 0);
			SetAnimatedPose(FaceMesh, bAnimated ? 1 : 0);
			Cpu.PickNow(FRay(FVector::ZeroVector, FVector::UpVector, true));
			const TArray<FRay> Rays = MakeHoverRays(Cpu, Meshes, 2000, 5 + Verdicts.Num());
			UE_LOGF(LogTemp, Display, "Benchmark.Picking: %ls %ls %d rays (%.1f s)", Body, Pose, Rays.Num(), FPlatformTime::Seconds() - BenchmarkStart);
			if (Rays.Num() < 2000)
			{
				AddWarning(FString::Printf(TEXT("%s: only %d hover rays"), Body, Rays.Num()));
				continue;
			}
			bMeasuredCharacter = true;

			// Warm hover samples (pose unchanged), 1 ray per frame.
			{
				FSeries CpuGame;
				for (int32 Sample = 0; Sample < NumWarm; ++Sample)
				{
					FCharacterTattooBuilderSurfaceHit Hit;
					uint64 Id = 0;
					Cpu.Tick();
					const double Start = FPlatformTime::Seconds();
					Cpu.Pick(Sample + 1, Rays[Sample], Hit, Id);
					CpuGame.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				}
				AddRow(TEXT("Picking on posed skin"), TEXT("CPU"), Character, Triangles, Pose, 1, TEXT("warm"), TEXT("game_thread_pick"), CpuGame, TEXT("-"), DataSource);
				AddRow(TEXT("Picking on posed skin"), TEXT("CPU"), Character, Triangles, Pose, 1, TEXT("warm"), TEXT("latency_to_hit"), CpuGame, TEXT("-"), DataSource);
				if (!bAnimated)
				{
					Verdict.CpuFrame = CpuGame.Median();
				}
			}
			if (Gpu)
			{
				FSeries Submit;
				FSeries Render;
				FSeries GpuTime;
				FSeries Latency;
				FSeries Blocking;
				for (int32 Sample = 0; Sample < NumWarm; ++Sample)
				{
					// Async: submit + poll (game thread), then wait for this request's result (latency as seen by the hover).
					FCharacterTattooBuilderSurfaceHit Hit;
					uint64 Id = 0;
					const uint64 RequestId = 1000 + Sample;
					const double Start = FPlatformTime::Seconds();
					Gpu->Pick(RequestId, Rays[Sample], Hit, Id);
					while (Id != RequestId && FPlatformTime::Seconds() - Start < 1.0)
					{
						FlushRenderingCommands();
						Gpu->Tick();
						Gpu->Pick(RequestId, Rays[Sample], Hit, Id);
					}
					if (Id != RequestId)
					{
						AddError(FString::Printf(TEXT("%s %s sample %d: async pick did not complete within 1 second."), Body, Pose, Sample));
						return false;
					}
					Submit.Add((FPlatformTime::Seconds() - Start) * 1000.0);
					Latency.Add((FPlatformTime::Seconds() - Start) * 1000.0);
					const FCharacterTattooBuilderPickTimings Timings = Gpu->GetLastTimings();
					Render.Add(Timings.RenderThreadMs);
					GpuTime.Add(Timings.GpuMs);
					const double BlockStart = FPlatformTime::Seconds();
					Gpu->PickNow(Rays[Sample]);
					Blocking.Add((FPlatformTime::Seconds() - BlockStart) * 1000.0);
				}
				const FString Positions = Gpu->GetLastTimings().PoseKey ? TEXT("compute_skinning") : TEXT("-");
				AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("warm"), TEXT("game_thread_submit_poll"), Submit, Positions, DataSource);
				AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("warm"), TEXT("render_thread"), Render, Positions, DataSource);
				AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("warm"), TEXT("gpu"), GpuTime, Positions, DataSource);
				AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("warm"), TEXT("latency_to_hit_async"), Latency, Positions, DataSource);
				AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("warm"), TEXT("latency_pick_now_blocking"), Blocking, Positions, DataSource);
				if (!bAnimated)
				{
					Verdict.GpuFrame = Submit.Median() + FMath::Max(0.0, Render.Median());
				}
			}

			// 100 rays per frame (warm).
			UE_LOGF(LogTemp, Display, "Benchmark.Picking: %ls %ls 100 rays (%.1f s)", Body, Pose, FPlatformTime::Seconds() - BenchmarkStart);
			{
				FSeries CpuHundred;
				for (int32 Frame = 0; Frame < 20; ++Frame)
				{
					const double Start = FPlatformTime::Seconds();
					for (int32 Ray = 0; Ray < 100; ++Ray)
					{
						FCharacterTattooBuilderSurfaceHit Hit;
						uint64 Id = 0;
						Cpu.Pick(Frame * 100 + Ray + 1, Rays[Frame * 100 + Ray], Hit, Id);
					}
					CpuHundred.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				}
				AddRow(TEXT("Picking on posed skin"), TEXT("CPU"), Character, Triangles, Pose, 100, TEXT("warm"), TEXT("game_thread_frame"), CpuHundred, TEXT("-"), DataSource);
				if (Gpu)
				{
					FSeries GpuHundred;
					FSeries GpuHundredLatency;
					for (int32 Frame = 0; Frame < 20; ++Frame)
					{
						const double Start = FPlatformTime::Seconds();
						for (int32 Ray = 0; Ray < 100; ++Ray)
						{
							FCharacterTattooBuilderSurfaceHit Hit;
							uint64 Id = 0;
							Gpu->Pick(50000 + Frame * 100 + Ray, Rays[Frame * 100 + Ray], Hit, Id);
						}
						GpuHundred.Add((FPlatformTime::Seconds() - Start) * 1000.0);
						Gpu->PickNow(Rays[Frame]);
						GpuHundredLatency.Add((FPlatformTime::Seconds() - Start) * 1000.0);
					}
					AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 100, TEXT("warm"), TEXT("game_thread_frame"), GpuHundred, TEXT("compute_skinning"), DataSource);
					AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 100, TEXT("warm"), TEXT("frame_until_all_done"), GpuHundredLatency, TEXT("compute_skinning"), DataSource);
				}
			}

			if (!bAnimated)
			{
				continue;
			}

			// Animated: the pose changes every frame (cold samples). CPU: pose key + capture + launch on the game thread, the rebuild
			// (skinning + normals + BVH) on a worker; a Pick right after the tick answers on the previous pose, PickNow waits for the new one.
			UE_LOGF(LogTemp, Display, "Benchmark.Picking: %ls %ls cold (%.1f s)", Body, Pose, FPlatformTime::Seconds() - BenchmarkStart);
			FSeries CpuTick;
			FSeries CpuPickStale;
			FSeries CpuRebuild;
			FSeries CpuCold;
			FSeries PoseKeyMs;
			FSeries GpuCold;
			FSeries GpuPoseUpload;
			FSeries GpuColdGpu;
			FSeries GpuColdRender;
			for (int32 Frame = 2; Frame < NumFrames + 2; ++Frame)
			{
				SetAnimatedPose(BodyMesh, Frame);
				SetAnimatedPose(FaceMesh, Frame);
				const FRay& Ray = Rays[Frame];
				double Start = FPlatformTime::Seconds();
				FCharacterTattooBuilderPosedPositions::ComputePoseKey(BodyMesh.Grid.Component);
				FCharacterTattooBuilderPosedPositions::ComputePoseKey(FaceMesh.Grid.Component);
				PoseKeyMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				Start = FPlatformTime::Seconds();
				Cpu.Tick();
				CpuTick.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				FCharacterTattooBuilderSurfaceHit Hit;
				uint64 Id = 0;
				Start = FPlatformTime::Seconds();
				Cpu.Pick(Frame, Ray, Hit, Id);
				CpuPickStale.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				Start = FPlatformTime::Seconds();
				Cpu.PickNow(Ray);
				CpuCold.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				CpuRebuild.Add(Cpu.GetLastTimings().PoseUpdateMs);
				if (Gpu)
				{
					Start = FPlatformTime::Seconds();
					Gpu->PickNow(Ray);
					GpuCold.Add((FPlatformTime::Seconds() - Start) * 1000.0);
					const FCharacterTattooBuilderPickTimings Timings = Gpu->GetLastTimings();
					GpuPoseUpload.Add(Timings.PoseUpdateMs);
					GpuColdGpu.Add(Timings.GpuMs);
					GpuColdRender.Add(Timings.RenderThreadMs);
				}
			}
			AddRow(TEXT("Picking on posed skin"), TEXT("CPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("game_thread_tick"), CpuTick, TEXT("-"), DataSource);
			AddRow(TEXT("Picking on posed skin"), TEXT("CPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("game_thread_pick_previous_pose"), CpuPickStale, TEXT("-"), DataSource);
			AddRow(TEXT("Picking on posed skin"), TEXT("CPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("latency_pick_now_new_pose"), CpuCold, TEXT("-"), DataSource);
			AddRow(TEXT("Posed positions for anchors"), TEXT("CPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("pose_key_game_thread"), PoseKeyMs, TEXT("-"), DataSource);
			AddRow(TEXT("Posed positions for anchors"), TEXT("CPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("rebuild_worker_skin_normals_bvh"), CpuRebuild, TEXT("-"), DataSource);
			Verdict.CpuPose = CpuRebuild.Median();
			Verdict.CpuFrame = CpuTick.Median() + CpuPickStale.Median() + CpuRebuild.Median();
			if (Gpu)
			{
				AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("latency_pick_now_new_pose"), GpuCold, TEXT("compute_skinning"), DataSource);
				AddRow(TEXT("Picking on posed skin"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("render_thread"), GpuColdRender, TEXT("compute_skinning"), DataSource);
				AddRow(TEXT("Posed positions for anchors"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("pose_upload_game_thread"), GpuPoseUpload, TEXT("compute_skinning"), DataSource);
				AddRow(TEXT("Posed positions for anchors"), TEXT("GPU"), Character, Triangles, Pose, 1, TEXT("cold"), TEXT("gpu_skinning_plus_raycast"), GpuColdGpu, TEXT("compute_skinning"), DataSource);
				Verdict.GpuPose = GpuPoseUpload.Median() + FMath::Max(0.0, GpuColdGpu.Median());
				Verdict.GpuFrame = GpuPoseUpload.Median() + FMath::Max(0.0, GpuColdRender.Median());

				// CPU vs GPU agreement on this animated pose (for the report).
				const TArray<FRay> AgreementRays = MakeHoverRays(Cpu, Meshes, 300, 77);
				const FAgreement Agreement = Compare(Cpu, *Gpu, AgreementRays);
				Verdict.Agreement = Agreement.Ratio();
				Csv += FString::Printf(TEXT("CpuVsGpu,both,%s,Body+Face,%d,animated,1,cold,same_triangle_ratio,%.4f,%.4f,%d,compute_skinning,%s\n"), *Character, Triangles,
					Agreement.Ratio(), Agreement.MaxPositionErrorCm, Agreement.NumCompared, *DataSource);
			}
		}
		if (!bMeasuredCharacter)
		{
			Verdicts.RemoveAll([&Character](const TPair<FString, FVerdict>& InVerdict)
			{
				return InVerdict.Key == Character;
			});
		}
		BodyMesh.Grid.Component->UnregisterComponent();
		FaceMesh.Grid.Component->UnregisterComponent();
	}

	// Proposal (interactive -> per-frame cost; GPU if the CPU costs > 2 ms per frame). The default stays "CPU" until the backend is decided.
	FString Md = TEXT("# Benchmark.Picking (S4-P)\n\nPlan §4.2 rows \"Picking on posed skin\" and \"Posed positions for anchors\". Medians in ms; raw rows in picking.csv.\n\n");
	Md += TEXT("| Character | CPU per frame (animated: game-thread tick + pick + worker-thread rebuild of body + face) | GPU per frame (game + render thread) | CPU pose rebuild | GPU pose (upload + GPU skin+cast) | CPU=GPU triangle | Proposal |\n|---|---|---|---|---|---|---|\n");
	FString Proposal;
	int32 NumGpu = 0;
	for (const TPair<FString, FVerdict>& Pair : Verdicts)
	{
		const FVerdict& V = Pair.Value;
		const bool bProposeGpu = V.CpuFrame > CpuFrameBudgetMs && V.GpuFrame >= 0.0 && V.GpuFrame < V.CpuFrame;
		NumGpu += bProposeGpu ? 1 : 0;
		Md += FString::Printf(TEXT("| %s | %s | %s | %s | %s | %s | %s |\n"), *Pair.Key, *Fmt(V.CpuFrame), *Fmt(V.GpuFrame), *Fmt(V.CpuPose), *Fmt(V.GpuPose),
			V.Agreement < 0.0 ? TEXT("n/a") : *FString::Printf(TEXT("%.1f %%"), 100.0 * V.Agreement), bProposeGpu ? TEXT("GPU") : TEXT("CPU"));
	}
	Proposal = Verdicts.IsEmpty() ? TEXT("no synthetic grid measured") : (NumGpu * 2 > Verdicts.Num() ? TEXT("GPU") : TEXT("CPU"));
	Md += FString::Printf(TEXT("\nProposal for Quality.PickerBackend: **%s** (CPU per-frame cost vs the %.0f ms rule). The default stays \"CPU\" until the user's §4.2 gate.\n"), *Proposal, CpuFrameBudgetMs);
	Md += TEXT("\nGPU timings are RDG timestamp deltas; on this Vulkan setup they resolve to 0.1 ms steps, so 0.100 means <= 0.1 ms. CPU \"latency_pick_now_new_pose\" includes waiting for the worker rebuild (task scheduling included).\n");
	Md += TEXT("\nGPU positions came from compute skinning (the test world is not rendered, so the GPU skin cache has no entry); viewport skin-cache timings are not measured by this synthetic test.\n");
	Md += FString::Printf(TEXT("\nTotal benchmark time: %.1f s.\n"), FPlatformTime::Seconds() - BenchmarkStart);

	const FString SavedDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TattooBuilder"), TEXT("Benchmarks"));
	IFileManager::Get().MakeDirectory(*SavedDir, true);
	const FString ArtifactDir = UE::CharacterEditTools::Tattoo::CompositorTests::GetArtifactDir();
	for (const FString& Dir : { SavedDir, ArtifactDir })
	{
		if (!FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(Dir, TEXT("picking.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			|| !FFileHelper::SaveStringToFile(Md, *FPaths::Combine(Dir, TEXT("picking.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			AddError(FString::Printf(TEXT("Failed to write picking benchmark artifacts to %s."), *Dir));
			return false;
		}
	}
	AddInfo(FString::Printf(TEXT("Picking benchmark written to %s and %s (picking.csv, picking.md). Proposal: %s"), *SavedDir, *ArtifactDir, *Proposal));
	TestTrue(TEXT("At least one synthetic grid measured"), !Verdicts.IsEmpty());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderGPUPickerReusesReadbacksTest, "CharacterCreationTools.TattooBuilder.GPUPicker.ReusesReadbacks",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

/** 50 sequential picks (Pick, then poll until its answer arrives) reuse the picker's readbacks and timestamp queries; the hits match fresh pickers. */
bool FCharacterTattooBuilderGPUPickerReusesReadbacksTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;

	if (!FCharacterTattooBuilderGPUPicker::IsAvailable())
	{
		return SkipOrFailWithoutTattooGPU(*this, TEXT("GPUPicker.ReusesReadbacks"));
	}
	FTestWorldWrapper WorldWrapper;
	if (!TestTrue(TEXT("Test world"), WorldWrapper.CreateTestWorld(EWorldType::Editor)))
	{
		return false;
	}
	FPosedGrid Grid;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("MakePosedGridComponent (%s)"), *Error), MakePosedGridComponent(WorldWrapper.GetTestWorld(), Grid, Error, 12, 12, 1.5f)))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Grid.Component->UnregisterComponent();
	};
	SetPosedGridBend(Grid, FRotator(25.0, 0.0, 5.0));
	FCharacterTattooBuilderPickSurface Surface;
	Surface.Surface = TEXT("Body");
	Surface.Data = TStrongObjectPtr<const UCharacterTattooBuilderSurfaceData>(Grid.SurfaceData);
	Surface.Component = Grid.Component;
	auto RayOf = [](int32 InIndex)
	{
		return FRay(FVector(-6.0 + InIndex * 0.24, 0.3 + 0.1 * (InIndex % 7), 20.0), FVector(0.0, 0.0, -1.0), true);
	};

	constexpr int32 NumPicks = 50;
	FCharacterTattooBuilderGPUPicker Gpu;
	Gpu.SetSurfaces({ Surface });
	TArray<FCharacterTattooBuilderSurfaceHit> Hits;
	int32 NumArrived = 0;
	for (int32 Index = 0; Index < NumPicks; ++Index)
	{
		const uint64 RequestId = 1000 + Index;
		FCharacterTattooBuilderSurfaceHit Hit;
		uint64 ResultId = 0;
		bool bArrived = Gpu.Pick(RequestId, RayOf(Index), Hit, ResultId) && ResultId == RequestId;
		for (int32 Poll = 0; Poll < 400 && !bArrived; ++Poll)
		{
			FlushRenderingCommands();
			Gpu.Tick();
			bArrived = Gpu.Pick(RequestId, RayOf(Index), Hit, ResultId) && ResultId == RequestId;
		}
		NumArrived += bArrived ? 1 : 0;
		Hits.Add(bArrived ? Hit : FCharacterTattooBuilderSurfaceHit());
	}
	FlushRenderingCommands();
	TestEqual(TEXT("Every pick answered"), NumArrived, NumPicks);
	TestTrue(FString::Printf(TEXT("%d picks create <= 2 readbacks (%llu)"), NumPicks, Gpu.GetNumReadbacksCreated()), Gpu.GetNumReadbacksCreated() <= 2);
	if (GSupportsTimestampRenderQueries)
	{
		TestTrue(FString::Printf(TEXT("%d picks create <= 4 timestamp queries (%llu)"), NumPicks, Gpu.GetNumQueriesCreated()), Gpu.GetNumQueriesCreated() <= 4);
	}

	// Same answers as fresh pickers (every 5th ray, one new picker each).
	int32 NumHits = 0;
	for (int32 Index = 0; Index < NumPicks; Index += 5)
	{
		FCharacterTattooBuilderGPUPicker Fresh;
		Fresh.SetSurfaces({ Surface });
		const FCharacterTattooBuilderSurfaceHit Expected = Fresh.PickNow(RayOf(Index));
		const FCharacterTattooBuilderSurfaceHit& Got = Hits[Index];
		NumHits += Expected.bHit ? 1 : 0;
		TestTrue(FString::Printf(TEXT("Ray %d: same hit as a fresh picker"), Index), Got.bHit == Expected.bHit
			&& (!Expected.bHit || (Got.Surface == Expected.Surface && Got.Triangle == Expected.Triangle && Got.WorldPosition.Equals(Expected.WorldPosition, 1.e-4))));
	}
	TestTrue(TEXT("The compared rays hit the grid"), NumHits >= 5);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
