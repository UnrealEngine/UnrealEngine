// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Sort.h"
#include "DynamicRHI.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/PlatformMisc.h"
#include "TattooBuilder/CharacterTattooBuilderStampPasses.h"
#include "Misc/AutomationTest.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "RHIGlobals.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestGates.h"
#include "Tests/TattooBuilder/CharacterTattooBuilderTestUtils.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderStampBuffers.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderStampProjection.h"

/**
 * The benchmark rows "Stamp projection + occlusion" and "Neck seams (paired)": the two stamp modes measured per operation, CPU
 * against GPU, into projection.csv / projection.md with a winner proposal by the decision rule (the default is not changed).
 *  - "CPU" mode: the exact CPU projection (the CPU reference of the stamp projection: clip + connected flood + occlusion) and the GPU patch raster.
 *  - "GPU" mode: the CPU connected flood without occlusion (CPU reference with bInExactOcclusion = false) and the GPU depth + projector raster.
 * Synthetic body/neck/face geometry and the analytic test clip keep these benchmark rows self-contained; the CSV records the source per row.
 */
namespace UE::CharacterEditTools::Tattoo::ProjectionBenchmark
{
	using namespace UE::CharacterEditTools::Tattoo::CompositorTests;

	static constexpr int32 NumWarmSamples = 10;
	/** Committed edit budget, and the decision rule factor (the GPU wins when it is at least this much faster). */
	static constexpr double CommitBudgetMs = 100.0;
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
	};

	struct FRow
	{
		FString Row;
		FString Mode;
		FString Surface;
		int32 Resolution = 0;
		int32 StampCm = 0;
		int32 Stamps = 0;
		FString Phase;
		FString Operation;
		FString Source;
		FSeries Series;
	};

	struct FResults
	{
		TArray<FRow> Rows;
		FRow& Get(const FString& InRow, const FString& InMode, const FString& InSurface, int32 InResolution, int32 InStampCm, int32 InStamps, const FString& InPhase,
			const FString& InOperation, const FString& InSource)
		{
			for (FRow& Row : Rows)
			{
				if (Row.Row == InRow && Row.Mode == InMode && Row.Surface == InSurface && Row.Resolution == InResolution && Row.StampCm == InStampCm && Row.Stamps == InStamps
					&& Row.Phase == InPhase && Row.Operation == InOperation)
				{
					return Row;
				}
			}
			FRow& Row = Rows.AddDefaulted_GetRef();
			Row.Row = InRow;
			Row.Mode = InMode;
			Row.Surface = InSurface;
			Row.Resolution = InResolution;
			Row.StampCm = InStampCm;
			Row.Stamps = InStamps;
			Row.Phase = InPhase;
			Row.Operation = InOperation;
			Row.Source = InSource;
			return Row;
		}
		double Median(const FString& InRow, const FString& InMode, const FString& InSurface, int32 InResolution, int32 InStampCm, int32 InStamps, const FString& InPhase,
			const FString& InOperation) const
		{
			for (const FRow& Row : Rows)
			{
				if (Row.Row == InRow && Row.Mode == InMode && Row.Surface == InSurface && Row.Resolution == InResolution && Row.StampCm == InStampCm && Row.Stamps == InStamps
					&& Row.Phase == InPhase && Row.Operation == InOperation)
				{
					return Row.Series.Median();
				}
			}
			return -1.0;
		}
	};

	static FString Fmt(double InValue)
	{
		return InValue < 0.0 ? FString(TEXT("n/a")) : FString::Printf(TEXT("%.2f"), InValue);
	}

	/** One synthetic benchmark surface: mesh + surface data for the CPU reference. */
	struct FBenchSurface
	{
		FString Name;
		FTestMesh Mesh;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data;
	};

	static UCharacterTattooBuilderSurfaceData* DataFromMesh(const FTestMesh& InMesh, const FString& InRevision)
	{
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		Data->Positions = InMesh.Positions;
		Data->Normals = InMesh.Normals;
		Data->UV0s = InMesh.UVs;
		Data->Indices = InMesh.Indices;
		for (const int32 VertexIndex : InMesh.Indices)
		{
			Data->TransferSourceUVs.Add(InMesh.UVs[VertexIndex]);
			Data->TransferTargetUVs.Add(InMesh.UVs[VertexIndex]);
		}
		Data->Revision = InRevision;
		Data->TopologyRevision = InRevision + TEXT("-topology");
		Data->GeometryRevision = InRevision + TEXT("-geometry");
		Data->PrototypeRevision = InRevision + TEXT("-prototype");
		UE::CharacterEditTools::Tattoo::Tests::FinalizeTestGeometry(Data);
		return Data;
	}

	/** Cylinder around Z (radius R, z in [Z0, Z1]), UVs over [UVMin, UVMax]: synthetic torso/neck with comparable triangle counts. */
	static FTestMesh MakeCylinder(float InRadius, float InZ0, float InZ1, int32 InCellsAround, int32 InCellsUp, const FVector2f& InUVMin, const FVector2f& InUVMax)
	{
		return MakeParametricMesh(InCellsAround, InCellsUp, [&](float InS, float InT, FVector3f& OutPosition, FVector3f& OutNormal)
		{
			const float Angle = InS * UE_TWO_PI;
			OutNormal = FVector3f(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f);
			OutPosition = OutNormal * InRadius + FVector3f(0.0f, 0.0f, FMath::Lerp(InZ1, InZ0, InT));
		}, InUVMin, InUVMax);
	}

	/** A stamp contribution of a configuration, in both modes, with the CPU-side preparation times. */
	struct FPreparedStamp
	{
		FCharacterTattooBuilderStampProjector Projector;
		bool bUsedReference = false;
		/** Per surface of the configuration. */
		TArray<TSharedPtr<const FCharacterTattooBuilderStampPatch>> Patches;
		TArray<TArray<int32>> Connected;
		TSharedPtr<const FCharacterTattooBuilderStampOccluders> Occluders;
		double ExactMs = -1.0;
		double FloodMs = -1.0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkProjectionTest, "CharacterCreationTools.TattooBuilder.Benchmark.Projection",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCharacterTattooBuilderBenchmarkProjectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::ProjectionBenchmark;

	if (!FCharacterTattooBuilderGPUCompositor::IsAvailable() || !UE::CharacterEditTools::Shaders::IsTattooStampShadersAvailable())
	{
		return UE::CharacterEditTools::Tattoo::Tests::SkipOrFailWithoutTattooGPU(*this, TEXT("the §4.2 projection rows"));
	}
	const UE::CharacterEditTools::Tattoo::Tests::FScopedEndOfPipeGpuTimestamps EndOfPipeTimestamps;
	const double BenchmarkStart = FPlatformTime::Seconds();

	const TSharedRef<FCharacterTattooBuilderInMemoryArtworkReader> Reader = MakeShared<FCharacterTattooBuilderInMemoryArtworkReader>();
	TArray<TStrongObjectPtr<UTexture2D>> Artworks;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const TArray<FColor> Pixels = MakePatternPixels(800 + Index, 256);
		UTexture2D* Texture = MakeTexture(Pixels, 256);
		Reader->Add(Texture, MakeImage(Pixels, 256));
		Artworks.Emplace(Texture);
	}
	FlushRenderingCommands();

	// Torso (r 15 cm, 60 cm, ~25k triangles) and head/neck (r 10 cm, ~8k triangles); the neck pair shares the ring z = 0.
	TArray<FBenchSurface> Surfaces;
	Surfaces.SetNum(2);
	FBenchSurface& Body = Surfaces[0];
	Body.Name = TEXT("SyntheticBody");
	Body.Mesh = MakeCylinder(15.0f, -60.0f, 0.0f, 128, 96, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f));
	FBenchSurface& Face = Surfaces[1];
	Face.Name = TEXT("SyntheticFace");
	Face.Mesh = MakeCylinder(10.0f, 0.0f, 20.0f, 96, 40, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f));
	for (FBenchSurface& Surface : Surfaces)
	{
		if (!Surface.Data)
		{
			Surface.Data.Reset(DataFromMesh(Surface.Mesh, TEXT("ProjectionBenchmark-") + Surface.Name));
		}
		AddInfo(FString::Printf(TEXT("Surface %s: %d synthetic triangles"), *Surface.Name, Surface.Mesh.NumTriangles()));
	}
	// Neck pair (seams row): synthetic neck cylinders share the ring z = 0.
	TArray<FBenchSurface> Pair;
	{
		FBenchSurface& NeckBody = Pair.AddDefaulted_GetRef();
		NeckBody.Name = TEXT("NeckBody");
		NeckBody.Mesh = MakeCylinder(6.0f, -20.0f, 0.0f, 96, 40, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f));
		NeckBody.Data.Reset(DataFromMesh(NeckBody.Mesh, TEXT("ProjectionBenchmark-NeckBody")));
		FBenchSurface& NeckFace = Pair.AddDefaulted_GetRef();
		NeckFace.Name = TEXT("NeckFace");
		NeckFace.Mesh = MakeCylinder(6.0f, 0.0f, 20.0f, 96, 40, FVector2f(0.02f, 0.02f), FVector2f(0.98f, 0.98f));
		NeckFace.Data.Reset(DataFromMesh(NeckFace.Mesh, TEXT("ProjectionBenchmark-NeckFace")));
	}

	// The CPU reference of the stamp projection on a set of surfaces (null when it can't be built).
	auto MakeSnapshot = [](const TArray<const FBenchSurface*>& InSurfaces, bool bInSeam, FText& OutError) -> TSharedPtr<const FCharacterTattooBuilderSkinSnapshot>
	{
		TArray<TSharedPtr<const FCharacterTattooBuilderSkinSurface>> Views;
		for (const FBenchSurface* Surface : InSurfaces)
		{
			TSharedPtr<FCharacterTattooBuilderSkinSurface> View = FCharacterTattooBuilderSkinSurface::Create(*Surface->Name, Surface->Data.Get(), {}, {}, OutError);
			if (!View)
			{
				return nullptr;
			}
			Views.Add(MoveTemp(View));
		}
		TArray<FText> Warnings;
		TSharedPtr<const FCharacterTattooBuilderSkinSnapshot> Snapshot = FCharacterTattooBuilderSkinSnapshot::Create(Views, bInSeam ? FCharacterTattooBuilderLimits().SeamEndpointToleranceCm : -1.0, Warnings);
		if (!Snapshot && !Warnings.IsEmpty())
		{
			OutError = Warnings[0];
		}
		return Snapshot;
	};

	// Prepares N stamps of one size on InSurfaces[0] (seam row: centred on the shared ring), both modes, timing the CPU-side work.
	FString ReferenceState;
	auto Prepare = [&](const TArray<const FBenchSurface*>& InSurfaces, const FCharacterTattooBuilderSkinSnapshot* InSnapshot, int32 InStampCm, int32 InCount, bool bInSeam,
		TArray<FPreparedStamp>& OutStamps)
	{
		FRandomStream Random(InStampCm * 1000 + InCount + (bInSeam ? 7 : 0));
		const FTestMesh& Anchor = InSurfaces[0]->Mesh;
		for (int32 Index = 0; Index < InCount; ++Index)
		{
			FPreparedStamp& Stamp = OutStamps.AddDefaulted_GetRef();
			// A vertex of the anchor surface (seam row: on the ring, z = 0) with a facing normal; frame right = horizontal.
			int32 Vertex = Random.RandRange(0, Anchor.Positions.Num() - 1);
			if (bInSeam)
			{
				for (int32 Try = 0; Try < 1000 && FMath::Abs(Anchor.Positions[Vertex].Z) > 1e-3f; ++Try)
				{
					Vertex = Random.RandRange(0, Anchor.Positions.Num() - 1);
				}
			}
			const FVector3f Normal = Anchor.Normals[Vertex];
			FVector3f Right = FVector3f::CrossProduct(Normal, FVector3f(0.0f, 0.0f, 1.0f));
			if (Right.SizeSquared() < 0.1f)
			{
				const FVector3f FallbackAxis = FMath::Abs(Normal.Z) < 0.9f ? FVector3f(0.0f, 0.0f, 1.0f) : FVector3f(1.0f, 0.0f, 0.0f);
				Right = FVector3f::CrossProduct(Normal, FallbackAxis).GetSafeNormal();
			}
			else
			{
				Right = Right.GetSafeNormal();
			}
			const float RotationDegrees = Random.FRandRange(-45.0f, 45.0f);
			Stamp.Projector = MakeProjector(Anchor.Positions[Vertex], Normal, Right, FVector2f(InStampCm, InStampCm), FMath::Clamp(InStampCm * 0.3f, 0.1f, 20.0f), 0.25f,
				RotationDegrees);

			bool bReferenceDone = false;
			if (InSnapshot)
			{
				// The CPU reference: anchor at the vertex's first triangle corner.
				const int32 Triangle = Anchor.Indices.IndexOfByKey(Vertex) / 3;
				const int32 Corner = Anchor.Indices.IndexOfByKey(Vertex) % 3;
				FCharacterTattooBuilderSurfaceAnchor SurfaceAnchor;
				SurfaceAnchor.Surface = *InSurfaces[0]->Name;
				SurfaceAnchor.SurfaceRevision = InSurfaces[0]->Data->TopologyRevision;
				SurfaceAnchor.Triangle = Triangle;
				SurfaceAnchor.Barycentric = FVector(Corner == 0 ? 1.0 : 0.0, Corner == 1 ? 1.0 : 0.0, Corner == 2 ? 1.0 : 0.0);
				SurfaceAnchor.Normal = FVector(Normal);
				SurfaceAnchor.Right = FVector(Right);
				SurfaceAnchor.Up = FVector(FVector3f::CrossProduct(Normal, Right));
				const FCharacterTattooBuilderLayer Layer = UE::CharacterEditTools::Tattoo::Tests::MakeStampLayer(SurfaceAnchor, FVector2D(InStampCm, InStampCm), nullptr, RotationDegrees,
					Stamp.Projector.SizeCm.Z, 1.0f, ECharacterTattooBuilderStampScope::Skin, 0.25f);
				FCharacterTattooBuilderProjectedPatch Exact;
				FCharacterTattooBuilderProjectedPatch Flood;
				FText Error;
				const double T0 = FPlatformTime::Seconds();
				const bool bExact = FCharacterTattooBuilderStampProjection::Project(*InSnapshot, Layer, 200000, true, true, [] { return false; }, Exact, Error);
				const double T1 = FPlatformTime::Seconds();
				const bool bFlood = bExact && FCharacterTattooBuilderStampProjection::Project(*InSnapshot, Layer, 200000, false, false, [] { return false; }, Flood, Error);
				const double T2 = FPlatformTime::Seconds();
				if (bExact && bFlood)
				{
					bReferenceDone = true;
					Stamp.bUsedReference = true;
					Stamp.Projector = Exact.Projector;
					Stamp.ExactMs = (T1 - T0) * 1000.0;
					Stamp.FloodMs = (T2 - T1) * 1000.0;
					for (const FBenchSurface* Surface : InSurfaces)
					{
						const int32 SnapshotIndex = InSnapshot->FindSurface(*Surface->Name);
						Stamp.Patches.Add(Exact.PerSurface.IsValidIndex(SnapshotIndex) ? Exact.PerSurface[SnapshotIndex] : nullptr);
						Stamp.Connected.Add(Flood.ConnectedTriangles.IsValidIndex(SnapshotIndex) ? Flood.ConnectedTriangles[SnapshotIndex] : TArray<int32>());
					}
					Stamp.Occluders = MoveTemp(Flood.Occluders);
				}
				else if (ReferenceState.IsEmpty())
				{
					ReferenceState = Error.ToString();
				}
			}
			if (!bReferenceDone)
			{
				// Stand-in: footprint triangles (flood stand-in) and their analytic clip (no occlusion: the meshes are convex).
				TSharedPtr<FCharacterTattooBuilderStampOccluders> Occluders = MakeShared<FCharacterTattooBuilderStampOccluders>();
				const double T0 = FPlatformTime::Seconds();
				for (const FBenchSurface* Surface : InSurfaces)
				{
					Stamp.Connected.Add(FindTrianglesInFootprint(Surface->Mesh, Stamp.Projector, 0.0f));
					for (const int32 Triangle : Stamp.Connected.Last())
					{
						for (int32 C = 0; C < 3; ++C)
						{
							Occluders->Positions.Add(Surface->Mesh.Positions[Surface->Mesh.Indices[Triangle * 3 + C]]);
						}
					}
				}
				const double T1 = FPlatformTime::Seconds();
				for (int32 S = 0; S < InSurfaces.Num(); ++S)
				{
					Stamp.Patches.Add(ClipToProjector(InSurfaces[S]->Mesh, Stamp.Projector, Stamp.Connected[S]));
				}
				const double T2 = FPlatformTime::Seconds();
				Stamp.FloodMs = (T1 - T0) * 1000.0;
				Stamp.ExactMs = (T1 - T0 + T2 - T1) * 1000.0;
				Stamp.Occluders = MoveTemp(Occluders);
			}
		}
	};

	FResults Results;
	int64 Revision = 1;
	const int32 Resolutions[] = { 1024, 2048, 4096 };
	const int32 StampSizes[] = { 6, 12, 30 };
	const int32 StampCounts[] = { 1, 10, 50 };

	struct FConfig
	{
		FString Row;
		FString Name;
		TArray<const FBenchSurface*> Surfaces;
		bool bSeam = false;
	};
	TArray<FConfig> Configs;
	for (const FBenchSurface& Surface : Surfaces)
	{
		Configs.Add({ TEXT("Stamp projection + occlusion"), Surface.Name, { &Surface }, false });
	}
	Configs.Add({ TEXT("Neck seams (paired)"), TEXT("Neck Body+Face"), { &Pair[0], &Pair[1] }, true });

	bool bReference = true;
	for (const FConfig& Config : Configs)
	{
		FText SnapshotError;
		const TSharedPtr<const FCharacterTattooBuilderSkinSnapshot> Snapshot = MakeSnapshot(Config.Surfaces, Config.bSeam, SnapshotError);
		if (!Snapshot && ReferenceState.IsEmpty())
		{
			ReferenceState = SnapshotError.ToString();
		}
		for (const int32 StampCm : StampSizes)
		{
			for (const int32 Count : StampCounts)
			{
				TArray<FPreparedStamp> Prepared;
				Prepare(Config.Surfaces, Snapshot.Get(), StampCm, Count, Config.bSeam, Prepared);
				bool bExactFromReference = Snapshot.IsValid() && !Prepared.IsEmpty();
				for (const FPreparedStamp& Stamp : Prepared)
				{
					bExactFromReference &= Stamp.bUsedReference;
				}
				bReference &= bExactFromReference;
				const FString PrepSource = bExactFromReference ? TEXT("S3-E CPU reference, CPU wall per edit") : TEXT("stand-in (footprint + analytic clip; needs S3-E), CPU wall");
				FSeries Exact;
				FSeries Flood;
				double ExactSum = 0.0;
				double FloodSum = 0.0;
				for (const FPreparedStamp& Stamp : Prepared)
				{
					ExactSum += Stamp.ExactMs;
					FloodSum += Stamp.FloodMs;
				}
				// A committed edit re-projects one stamp (the others hit the projection cache): per-stamp median, plus the cold total.
				for (const FPreparedStamp& Stamp : Prepared)
				{
					Results.Get(Config.Row, TEXT("CPU"), Config.Name, 0, StampCm, Count, TEXT("cold"), TEXT("cpu_projection_per_stamp"), PrepSource).Series.Add(Stamp.ExactMs);
					Results.Get(Config.Row, TEXT("GPU"), Config.Name, 0, StampCm, Count, TEXT("cold"), TEXT("cpu_flood_per_stamp"), PrepSource).Series.Add(Stamp.FloodMs);
				}
				Results.Get(Config.Row, TEXT("CPU"), Config.Name, 0, StampCm, Count, TEXT("cold"), TEXT("cpu_projection_all_stamps"), PrepSource).Series.Add(ExactSum);
				Results.Get(Config.Row, TEXT("GPU"), Config.Name, 0, StampCm, Count, TEXT("cold"), TEXT("cpu_flood_all_stamps"), PrepSource).Series.Add(FloodSum);

				TArray<TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry>> Geometries;
				for (const FBenchSurface* Surface : Config.Surfaces)
				{
					Geometries.Add(Surface->Mesh.MakeGeometry(TEXT("ProjectionBenchmark-") + Surface->Name));
				}
				for (const int32 Resolution : Resolutions)
				{
					TArray<TUniquePtr<FTargets>> Targets;
					for (int32 S = 0; S < Config.Surfaces.Num(); ++S)
					{
						Targets.Add(MakeUnique<FTargets>(Resolution));
					}
					for (const bool bProjectorMode : { false, true })
					{
						const FString Mode = bProjectorMode ? TEXT("GPU") : TEXT("CPU");
						// A fresh compositor per configuration: the first sample is cold (buffer uploads, PSOs, depth target).
						FCharacterTattooBuilderGPUCompositor Gpu;
						Gpu.SetCollectStageTimings(true);
						for (int32 Sample = 0; Sample <= NumWarmSamples; ++Sample)
						{
							FCharacterTattooBuilderCompositeRequest Request;
							Request.Revision = Revision++;
							for (int32 S = 0; S < Config.Surfaces.Num(); ++S)
							{
								FCharacterTattooBuilderSurfaceRequest Surface = MakeSurfaceRequest(*Config.Surfaces[S]->Name, Resolution, {}, *Targets[S]);
								Surface.TargetGeneration = static_cast<uint64>(Request.Revision);
								for (int32 Index = 0; Index < Prepared.Num(); ++Index)
								{
									const FPreparedStamp& Stamp = Prepared[Index];
									UTexture2D* Artwork = Artworks[Index % Artworks.Num()].Get();
									if (bProjectorMode)
									{
										if (!Stamp.Connected[S].IsEmpty())
										{
											Surface.Stamps.Add(MakeProjectorStamp(Artwork, Stamp.Projector, Stamp.Connected[S], Stamp.Occluders, Geometries[S], 1.0f, Index));
										}
									}
									else if (Stamp.Patches[S] && !Stamp.Patches[S]->TargetUVs.IsEmpty())
									{
										Surface.Stamps.Add(MakePatchStamp(Artwork, Stamp.Patches[S], 1.0f, 0.25f, Index));
									}
								}
								Request.Surfaces.Add(MoveTemp(Surface));
							}
							FCharacterTattooBuilderCompositeStats Stats;
							if (!SubmitAndWait(Gpu, MoveTemp(Request), &Stats) || !Stats.bSucceeded)
							{
								AddError(FString::Printf(TEXT("%s %s %d %d cm x %d: the stamp composite did not complete."), *Mode, *Config.Name, Resolution, StampCm, Count));
								return false;
							}
							const FCharacterTattooBuilderStageTimings& Stage = Gpu.GetLastStageTimings();
							const FString Phase = Sample == 0 ? TEXT("cold") : TEXT("warm");
							auto Record = [&](const TCHAR* InOperation, double InValue, const TCHAR* InSource)
							{
								Results.Get(Config.Row, Mode, Config.Name, Resolution, StampCm, Count, Phase, InOperation, InSource).Series.Add(InValue);
							};
							Record(TEXT("game_thread"), Stats.GameThreadMs, TEXT("game thread wall (Submit)"));
							Record(TEXT("render_thread"), Stats.RenderThreadMs, TEXT("render thread wall (graph setup + execute)"));
							Record(TEXT("gpu_total"), Stats.GpuMs, TEXT("GPU timestamps (whole graph)"));
							Record(TEXT("gpu_stamp_raster"), Stage.StampMs, TEXT("GPU timestamps (patch / projector raster)"));
							Record(TEXT("gpu_stamp_depth"), Stage.StampDepthMs, TEXT("GPU timestamps (projector depth maps)"));
							Record(TEXT("gpu_wall"), Stage.GpuWallMs, TEXT("render thread wall: idle GPU -> graph -> submit and block"));
							Record(TEXT("end_to_end"), Stats.EndToEndMs, TEXT("submit -> OnDone on the game thread (Flush)"));
						}
					}
				}
			}
		}
	}

	// CSV.
	FString Csv = TEXT("row,mode,surface,resolution,stamp_cm,stamps,phase,operation,samples,median_ms,p95_ms,source\n");
	for (const FRow& Row : Results.Rows)
	{
		Csv += FString::Printf(TEXT("%s,%s,%s,%d,%d,%d,%s,%s,%d,%.3f,%.3f,\"%s\"\n"), *Row.Row, *Row.Mode, *Row.Surface, Row.Resolution, Row.StampCm, Row.Stamps, *Row.Phase, *Row.Operation,
			Row.Series.Values.Num(), Row.Series.Median(), Row.Series.P95(), *Row.Source);
	}

	// Summary + winner proposal (decision rule: GPU when >= 1.5x faster, or when only it meets the budget). An edit = re-project one stamp
	// (cold CPU work) + composite every stamp (warm GPU); 2K, 12 cm, 10 stamps.
	FString Md = TEXT("# Tattoo builder stamp projection benchmark (S3-F, Plan §4.2)\n\n");
	Md += FString::Printf(TEXT("- Date: %s\n- GPU: %s (RHI %s)\n- CPU: %s, %d logical cores\n- Samples: 1 cold + %d warm per GPU configuration (fresh compositor each); median.\n"),
		*FDateTime::Now().ToIso8601(), *GRHIAdapterName, GDynamicRHI ? GDynamicRHI->GetName() : TEXT("?"), *FPlatformMisc::GetCPUBrand().TrimStartAndEnd(),
		FPlatformMisc::NumberOfCoresIncludingHyperthreads(), NumWarmSamples);
	Md += FString::Printf(TEXT("- Surfaces: synthetic body/face geometry. CPU projection: %s.\n"),
		bReference ? TEXT("S3-E CPU reference") : *FString::Printf(TEXT("stand-in (footprint + analytic clip) because the S3-E CPU reference is not available: \"%s\""), *ReferenceState));
	Md += TEXT("- \"CPU\" mode = exact CPU projection (clip + flood + occlusion) + GPU patch raster. \"GPU\" mode = CPU connected flood without occlusion + GPU projector depth + receiver raster.\n\n");
	Md += TEXT("## Medians at 2K (ms): edit = one re-projected stamp (CPU, cold) + GPU composite of all stamps (end to end, warm)\n\n| Row | Surface | Stamp cm | Stamps | CPU mode: projection | CPU mode: composite | CPU mode edit | GPU mode: flood | GPU mode: composite | GPU mode edit | GPU raster CPU/GPU mode |\n|---|---|---|---|---|---|---|---|---|---|---|\n");
	struct FVerdictInput
	{
		double CpuEdit = -1.0;
		double GpuEdit = -1.0;
	};
	TMap<FString, FVerdictInput> Verdicts;
	for (const FConfig& Config : Configs)
	{
		for (const int32 StampCm : StampSizes)
		{
			for (const int32 Count : StampCounts)
			{
				const double Projection = Results.Median(Config.Row, TEXT("CPU"), Config.Name, 0, StampCm, Count, TEXT("cold"), TEXT("cpu_projection_per_stamp"));
				const double FloodTime = Results.Median(Config.Row, TEXT("GPU"), Config.Name, 0, StampCm, Count, TEXT("cold"), TEXT("cpu_flood_per_stamp"));
				const double CpuComposite = Results.Median(Config.Row, TEXT("CPU"), Config.Name, 2048, StampCm, Count, TEXT("warm"), TEXT("end_to_end"));
				const double GpuComposite = Results.Median(Config.Row, TEXT("GPU"), Config.Name, 2048, StampCm, Count, TEXT("warm"), TEXT("end_to_end"));
				const double CpuRaster = Results.Median(Config.Row, TEXT("CPU"), Config.Name, 2048, StampCm, Count, TEXT("warm"), TEXT("gpu_total"));
				const double GpuRaster = Results.Median(Config.Row, TEXT("GPU"), Config.Name, 2048, StampCm, Count, TEXT("warm"), TEXT("gpu_total"));
				const double CpuEdit = Projection >= 0.0 && CpuComposite >= 0.0 ? Projection + CpuComposite : -1.0;
				const double GpuEdit = FloodTime >= 0.0 && GpuComposite >= 0.0 ? FloodTime + GpuComposite : -1.0;
				Md += FString::Printf(TEXT("| %s | %s | %d | %d | %s | %s | %s | %s | %s | %s | %s / %s |\n"), *Config.Row, *Config.Name, StampCm, Count, *Fmt(Projection), *Fmt(CpuComposite),
					*Fmt(CpuEdit), *Fmt(FloodTime), *Fmt(GpuComposite), *Fmt(GpuEdit), *Fmt(CpuRaster), *Fmt(GpuRaster));
				if (StampCm == 12 && Count == 10)
				{
					FVerdictInput& Input = Verdicts.FindOrAdd(Config.Row);
					Input.CpuEdit = FMath::Max(Input.CpuEdit, CpuEdit);
					Input.GpuEdit = FMath::Max(Input.GpuEdit, GpuEdit);
				}
			}
		}
	}
	Md += TEXT("\n## Plan §4.2 rows (2K, 12 cm, 10 stamps; worst surface) and winner proposal\n\n| Operation | \"CPU\" mode edit (ms) | \"GPU\" mode edit (ms) | CPU / GPU | Proposal |\n|---|---|---|---|---|\n");
	FString Proposal;
	for (const TPair<FString, FVerdictInput>& VerdictPair : Verdicts)
	{
		FString Winner = TEXT("n/a");
		if (VerdictPair.Value.CpuEdit >= 0.0 && VerdictPair.Value.GpuEdit >= 0.0)
		{
			const bool bGpuFaster = VerdictPair.Value.GpuEdit * GpuWinFactor <= VerdictPair.Value.CpuEdit;
			const bool bOnlyGpuMeetsBudget = VerdictPair.Value.GpuEdit <= CommitBudgetMs && VerdictPair.Value.CpuEdit > CommitBudgetMs;
			Winner = bGpuFaster || bOnlyGpuMeetsBudget ? TEXT("GPU") : TEXT("CPU (GPU not >= 1.5x faster)");
		}
		Md += FString::Printf(TEXT("| %s | %s | %s | %s | %s |\n"), *VerdictPair.Key, *Fmt(VerdictPair.Value.CpuEdit), *Fmt(VerdictPair.Value.GpuEdit),
			VerdictPair.Value.GpuEdit > 0.0 && VerdictPair.Value.CpuEdit >= 0.0 ? *FString::Printf(TEXT("%.2fx"), VerdictPair.Value.CpuEdit / VerdictPair.Value.GpuEdit) : TEXT("-"), *Winner);
		Proposal += FString::Printf(TEXT("%s: %s; "), *VerdictPair.Key, *Winner);
	}
	Md += FString::Printf(TEXT("\nProposal for Quality.StampProjection (the default stays \"CPU\" until the §4.2 gate): %s%s\n"), *Proposal,
		bReference ? TEXT("") : TEXT(" Provisional: the synthetic benchmark uses the analytic stand-in because the S3-E CPU reference is unavailable."));
	Md += FString::Printf(TEXT("\nTotal benchmark time: %.1f s.\n"), FPlatformTime::Seconds() - BenchmarkStart);

	const FString SavedDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TattooBuilder"), TEXT("Benchmarks"));
	IFileManager::Get().MakeDirectory(*SavedDir, true);
	const FString ArtifactDir = GetArtifactDir();
	for (const FString& Dir : { SavedDir, ArtifactDir })
	{
		if (!FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(Dir, TEXT("projection.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			|| !FFileHelper::SaveStringToFile(Md, *FPaths::Combine(Dir, TEXT("projection.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			AddError(FString::Printf(TEXT("Failed to write projection benchmark artifacts to %s."), *Dir));
			return false;
		}
	}
	AddInfo(FString::Printf(TEXT("Projection benchmark written to %s and %s (projection.csv, projection.md). Proposal: %s"), *SavedDir, *ArtifactDir, *Proposal));
	if (!bReference)
	{
		AddWarning(FString::Printf(TEXT("needs S3-E: the CPU projection rows use the analytic stand-in (the CPU reference said \"%s\"); the geometry is synthetic."), *ReferenceState));
	}

	// Compositor budget: 10 stamps + 40 UV layers, Face + Body at 2K, committed edit end to end <= 100 ms with the default ("CPU") mode.
	{
		TArray<FPreparedStamp> BodyStamps;
		TArray<FPreparedStamp> FaceStamps;
		Prepare({ &Body }, nullptr, 12, 5, false, BodyStamps);
		Prepare({ &Face }, nullptr, 12, 5, false, FaceStamps);
		FRandomStream Random(99);
		TArray<FCharacterTattooBuilderCompositeLayer> Layers;
		for (int32 Index = 0; Index < 20; ++Index)
		{
			Layers.Add(MakeCompositeLayer(Artworks[Index % Artworks.Num()].Get(), Random.FRandRange(0.3f, 1.0f), FVector2f(Random.FRandRange(0.15f, 0.85f), Random.FRandRange(0.15f, 0.85f)),
				FVector2f(Random.FRandRange(0.1f, 0.3f), Random.FRandRange(0.1f, 0.3f)), Random.FRandRange(-180.0f, 180.0f)));
			Layers.Last().StackIndex = Index * 2;
		}
		const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> BodyTransfer = FCharacterTattooBuilderUVTransferBuffers::FindOrCreate(Body.Data.Get());
		if (!TestTrue(TEXT("C11 Body UV transfer buffers are available"), BodyTransfer.IsValid()))
		{
			return false;
		}
		FTargets BodyTargets(2048);
		FTargets FaceTargets(2048);
		FCharacterTattooBuilderGPUCompositor Gpu;
		FSeries EndToEnd;
		for (int32 Sample = 0; Sample <= NumWarmSamples; ++Sample)
		{
			FCharacterTattooBuilderCompositeRequest Request;
			Request.Revision = Revision++;
			for (int32 S = 0; S < 2; ++S)
			{
				const TArray<FPreparedStamp>& Stamps = S == 0 ? BodyStamps : FaceStamps;
				const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = S == 0 ? BodyTransfer : nullptr;
				FCharacterTattooBuilderSurfaceRequest Surface = MakeSurfaceRequest(S == 0 ? TEXT("Body") : TEXT("Face"), 2048, Layers, S == 0 ? BodyTargets : FaceTargets, Transfer,
					S == 0 ? 2048 / 256 : 0);
				for (int32 Index = 0; Index < Stamps.Num(); ++Index)
				{
					Surface.Stamps.Add(MakePatchStamp(Artworks[Index % Artworks.Num()].Get(), Stamps[Index].Patches[0], 1.0f, 0.25f, Index * 8 + 1));
				}
				Request.Surfaces.Add(MoveTemp(Surface));
			}
			FCharacterTattooBuilderCompositeStats Stats;
			if (!SubmitAndWait(Gpu, MoveTemp(Request), &Stats) || !Stats.bSucceeded)
			{
				AddError(FString::Printf(TEXT("C11 sample %d: Face+Body composite did not succeed."), Sample));
				return false;
			}
			if (Sample > 0)
			{
				EndToEnd.Add(Stats.EndToEndMs);
			}
		}
		AddInfo(FString::Printf(TEXT("C11: Face + Body at 2K, 10 stamps + 40 UV layers, GPU patch mode: %.2f ms end to end (median of %d warm; budget %.0f ms; projection runs off the game thread and is cached)."),
			EndToEnd.Median(), NumWarmSamples, CommitBudgetMs));
		TestTrue(TEXT("C11: 10 stamps + 40 UV layers, Face + Body at 2K is measured"), EndToEnd.Median() >= 0.0);
		UE::CharacterEditTools::Tattoo::Tests::CheckTattooPerfBudget(*this, FString::Printf(TEXT("C11: 10 stamps + 40 UV layers, Face + Body at 2K <= %.0f ms end to end (got %.2f ms)"),
			CommitBudgetMs, EndToEnd.Median()), EndToEnd.Median() <= CommitBudgetMs);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
