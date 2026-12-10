// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneBenchmark.h"
#include "Camera/CameraActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "ModularTestSuite.h"
#include "PlayCheckSceneRecorder.h"
#include "PlayCheckSceneSnapshot.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StaticMeshCompiler.h"
#if WITH_TOOLSET_REGISTRY_BENCH
#include "Policies/CondensedJsonPrintPolicy.h"
#include "ToolsetRegistry/ToolsetJsonConverter.h"
#endif
#if WITH_EDITOR
#include "Exporters/Exporter.h"
#include "Misc/StringOutputDevice.h"
#include "UnrealExporter.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSceneBenchmark)

namespace PlayCheckSceneBenchmark
{
	// What a recorder would keep per actor per frame.
	struct FSample
	{
		uint32 Id = 0;
		FVector3f Location = FVector3f::ZeroVector;
		FRotator3f Rotation = FRotator3f::ZeroRotator;
		FVector3f Velocity = FVector3f::ZeroVector;
	};

#if WITH_TOOLSET_REGISTRY_BENCH
	// ToolsetRegistry's own struct-to-JSON pipeline, the one a tool's return value goes through. Its entry points are
	// protected statics, so a using-declaration in a subclass reaches them.
	struct FRegistryJson : UE::ToolsetRegistry::FToolsetJsonConverter
	{
		using FToolsetJsonConverter::ToolsetStructToJsonData;
	};

	FString RegistryJson(const UScriptStruct& Struct, const void* Value)
	{
		FString Text;
		const TSharedPtr<FJsonObject> Object = FRegistryJson::ToolsetStructToJsonData(&Struct, Value);
		FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
		return Text;
	}
#endif

	// Median of Iterations runs of Body, in milliseconds. The median keeps one slow outlier (a GC, a page fault)
	// from deciding the result.
	double MedianMs(const int32 Iterations, const TFunctionRef<void()> Body)
	{
		TArray<double> Times;
		for (int32 Iteration = 0; Iteration < Iterations; ++Iteration)
		{
			const double Start = FPlatformTime::Seconds();
			Body();
			Times.Add((FPlatformTime::Seconds() - Start) * 1000.0);
		}
		Times.Sort();
		return Times[Times.Num() / 2];
	}
}

void UPlayCheckSceneTest_Benchmark::RunTest_Implementation(UModularTestSuite* Suite)
{
	UStaticMesh* const CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	TEST_REQUIRE_VALID(TEXT("engine cube"), CubeMesh);
#if WITH_EDITOR
	FStaticMeshCompilingManager::Get().FinishCompilation({ CubeMesh });
#endif
	// Movable cubes 3 m apart in a 100-wide grid, a stand-in for props and pickups; each step adds to the last.
	int32 Spawned = 0;
	for (const int32 ActorCount : { 100, 1000, 5000 })
	{
		for (; Spawned < ActorCount; ++Spawned)
		{
			AActor* const Actor = Spawn(Suite, *FString::Printf(TEXT("Bench_%d"), Spawned),
				FVector((Spawned % 100 - 50) * 300.0, (Spawned / 100 - 25) * 300.0, 50.0), { TEXT("Bench") });
			TEST_REQUIRE_VALID(TEXT("spawned cube"), Actor);
			UStaticMeshComponent* const Mesh = CastChecked<AStaticMeshActor>(Actor)->GetStaticMeshComponent();
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetStaticMesh(CubeMesh);
		}
		Measure(Suite, ActorCount);
	}
}

void UPlayCheckSceneTest_Benchmark::Measure(UModularTestSuite* Suite, const int32 ActorCount)
{
	using namespace PlayCheckSceneBenchmark;
	UWorld* const World = Suite->GetTestWorld();

	const int32 Iterations = ActorCount >= 5000 ? 5 : 15;
	auto Report = [this, ActorCount](const TCHAR* Stage, const double Ms, const int64 Bytes = -1)
	{
		const FString Line = Bytes >= 0
			? FString::Printf(TEXT("[PlayCheckSceneBench] actors=%d stage=%s ms=%.3f us_per_actor=%.3f bytes=%lld bytes_per_actor=%.1f"), ActorCount, Stage, Ms, Ms * 1000.0 / ActorCount, Bytes, static_cast<double>(Bytes) / ActorCount)
			: FString::Printf(TEXT("[PlayCheckSceneBench] actors=%d stage=%s ms=%.3f us_per_actor=%.3f"), ActorCount, Stage, Ms, Ms * 1000.0 / ActorCount);
		UE_LOGF(LogTemp, Display, "%ls", *Line);
		AddMessage(Line);
		AddTelemetryData(FString::Printf(TEXT("%s_ms"), Stage), Ms, FString::Printf(TEXT("actors=%d"), ActorCount));
	};

	// 1. The floor: just walking the world's actors.
	int32 Walked = 0;
	Report(TEXT("iterate"), MedianMs(Iterations, [&]() { Walked = 0; for (TActorIterator<AActor> It(World); It; ++It) { ++Walked; } }));

	// 2. What a recorder needs per frame: id, transform and velocity into a flat array.
	TArray<FSample> Samples;
	Samples.Reserve(Walked);
	Report(TEXT("sample"), MedianMs(Iterations, [&]()
	{
		Samples.Reset();
		uint32 Id = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			FSample& Sample = Samples.AddDefaulted_GetRef();
			Sample.Id = Id++;
			Sample.Location = FVector3f(It->GetActorLocation());
			Sample.Rotation = FRotator3f(It->GetActorRotation());
			Sample.Velocity = FVector3f(It->GetVelocity());
		}
	}));

	// 3. The snapshot's per-actor component walks, on their own: classifying (any gameplay primitive?) and bounds.
	int32 WithPrimitives = 0;
	Report(TEXT("classify"), MedianMs(Iterations, [&]()
	{
		WithPrimitives = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TInlineComponentArray<UPrimitiveComponent*> Primitives;
			It->GetComponents(Primitives);
			WithPrimitives += Primitives.ContainsByPredicate([](const UPrimitiveComponent* P) { return P->IsRegistered() && !P->IsEditorOnly() && (P->IsVisible() || P->IsCollisionEnabled()); });
		}
	}));
	Report(TEXT("bounds"), MedianMs(Iterations, [&]()
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			FBox Bounds(ForceInit);
			TInlineComponentArray<UPrimitiveComponent*> Primitives;
			It->GetComponents(Primitives, true);
			for (const UPrimitiveComponent* const Primitive : Primitives)
			{
				Bounds += Primitive->Bounds.GetBox();
			}
		}
	}));

	// 4. Whole snapshots as typed structs, the phases the snapshot reports about itself, and the struct turned into JSON
	// two ways: FJsonObjectConverter (console files, JSON Lines) and ToolsetRegistry's pipeline (what an agent receives).
	FPlayCheckSceneQuery Summary = MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Summary);
	Report(TEXT("snapshot_summary"), MedianMs(Iterations, [&]() { (void)UE::PlayCheckScene::TakeSnapshot(*World, Summary); }));

	FPlayCheckSceneQuery Standard = MakeQuery(TEXT("point:0,0,0"), EPlayCheckSceneDetail::Standard);
	Standard.MaxActors = UE::PlayCheckScene::MaxActorsCeiling;
	FPlayCheckSceneSnapshot Snapshot;
	double Ms = MedianMs(Iterations, [&]() { Snapshot = UE::PlayCheckScene::TakeSnapshot(*World, Standard).StealValue(); });
	Report(TEXT("snapshot_standard.struct"), Ms);
	Report(TEXT("snapshot_standard.collect"), Snapshot.Stats.Timing.CollectUs / 1000.0);
	Report(TEXT("snapshot_standard.sort"), Snapshot.Stats.Timing.SortUs / 1000.0);
	Report(TEXT("snapshot_standard.count"), Snapshot.Stats.Timing.CountUs / 1000.0);
	Report(TEXT("snapshot_standard.describe"), Snapshot.Stats.Timing.DescribeUs / 1000.0);
	FString Text;
	Ms = MedianMs(Iterations, [&]() { Text = UE::PlayCheckScene::ToJson(Snapshot); });
	Report(TEXT("snapshot_standard.to_json_converter"), Ms, Text.Len());
	AddMessage(FString::Printf(TEXT("[PlayCheckSceneBench] actors=%d standard snapshot lists %d actors, %.0f chars per listed actor"), ActorCount, Snapshot.Stats.Returned,
		static_cast<double>(Text.Len()) / FMath::Max(Snapshot.Stats.Returned, 1)));
#if WITH_TOOLSET_REGISTRY_BENCH
	Ms = MedianMs(Iterations, [&]() { Text = PlayCheckSceneBenchmark::RegistryJson(*FPlayCheckSceneSnapshot::StaticStruct(), &Snapshot); });
	Report(TEXT("snapshot_standard.to_registry_json"), Ms, Text.Len());
#endif

	// 6. The same per-frame samples in other formats: hand-streamed JSON Lines (no DOM), and raw binary.
	TStringBuilder<4096> Lines;
	Ms = MedianMs(Iterations, [&]()
	{
		Lines.Reset();
		for (const FSample& Sample : Samples)
		{
			Lines.Appendf(TEXT("{\"id\":%u,\"l\":[%.0f,%.0f,%.0f],\"r\":[%.0f,%.0f,%.0f],\"v\":[%.0f,%.0f,%.0f]}\n"), Sample.Id,
				Sample.Location.X, Sample.Location.Y, Sample.Location.Z, Sample.Rotation.Pitch, Sample.Rotation.Yaw, Sample.Rotation.Roll,
				Sample.Velocity.X, Sample.Velocity.Y, Sample.Velocity.Z);
		}
	});
	Report(TEXT("format_json_lines"), Ms, Lines.Len());
	TArray<uint8> Binary;
	Ms = MedianMs(Iterations, [&]()
	{
		Binary.SetNumUninitialized(Samples.Num() * sizeof(FSample));
		FMemory::Memcpy(Binary.GetData(), Samples.GetData(), Binary.Num());
	});
	Report(TEXT("format_binary"), Ms, Binary.Num());

#if WITH_EDITOR
	// 7. T3D, as the editor's copy and paste writes it: every property of every actor and component, as text.
	TUniquePtr<FExportObjectInnerContext> Context;
	Report(TEXT("format_t3d.context"), MedianMs(1, [&]() { Context = MakeUnique<FExportObjectInnerContext>(); }));
	FStringOutputDevice T3D;
	Ms = MedianMs(ActorCount >= 5000 ? 1 : 3, [&]()
	{
		T3D.Reset();
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			UExporter::ExportToOutputDevice(Context.Get(), *It, nullptr, T3D, TEXT("T3D"), 0, PPF_ExportsNotFullyQualified | PPF_Copy | PPF_Delimited);
		}
	});
	Report(TEXT("format_t3d"), Ms, T3D.Len());
#endif

	// 8. Streaming: the recorder's own cost per frame on the game thread (as it measures itself), with nothing moving
	// and with every cube moving, then the background JSON Lines conversion and reading frames back on demand.
	UPlayCheckSceneRecorder* const Recorder = World->GetSubsystem<UPlayCheckSceneRecorder>();
	TEST_REQUIRE_VALID(TEXT("recorder"), Recorder);
	TArray<AActor*> Cubes;
	for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
	{
		if (It->Tags.Contains(TEXT("Bench")))
		{
			Cubes.Add(*It);
		}
	}
	constexpr int32 RecordedFrames = 60;
	// Properties: game properties to record on every cube; bChangeProperties changes one on every cube every frame, the worst case.
	auto Record = [&](const TCHAR* Stage, const bool bMoveAll, const bool bFiles, const TArray<FString>& Properties = {}, const bool bChangeProperties = false)
		-> TOptional<FPlayCheckSceneRecordingStatus>
	{
		FPlayCheckSceneRecordOptions Options;
		Options.Subject = TEXT("point:0,0,0");
		Options.Name = FString::Printf(TEXT("Bench_%d_%s"), ActorCount, Stage);
		Options.bWriteBinaryFile = bFiles;
		Options.bWriteJsonLines = bFiles;
		Options.Properties = Properties;
		TValueOrError<FPlayCheckSceneRecordingStatus, FString> Started = Recorder->StartRecording(Options);
		if (Started.HasError())
		{
			AddError(FString::Printf(TEXT("%s: %s"), Stage, *Started.GetError()));
			return {};
		}
		for (int32 Frame = 0; Frame < RecordedFrames; ++Frame)
		{
			for (AActor* const Cube : Cubes)
			{
				if (bMoveAll)
				{
					Cube->AddActorWorldOffset(FVector(1.0, 0.0, 0.0));
				}
				if (bChangeProperties)
				{
					Cube->CustomTimeDilation = 1.0f + 0.01f * static_cast<float>(Frame);
				}
			}
			// The engine loop does not run during a test; recordings stamp frames with this counter.
			++GFrameCounter;
			World->Tick(LEVELTICK_All, 1.0f / 60.0f);
		}
		TValueOrError<FPlayCheckSceneRecordingStatus, FString> Stopped = Recorder->StopRecording();
		if (Stopped.HasError())
		{
			AddError(FString::Printf(TEXT("%s: could not stop"), Stage));
			return {};
		}
		const FPlayCheckSceneRecordingStatus& Status = Stopped.GetValue();
		Report(*FString::Printf(TEXT("%s.sample_avg"), Stage), Status.SampleUsAverage / 1000.0, Status.BytesPerFrame);
		Report(*FString::Printf(TEXT("%s.sample_max"), Stage), Status.SampleUsMax / 1000.0);
		return Status;
	};
	Record(TEXT("record_still"), false, false);
	Record(TEXT("record_moving"), true, false);
	const TArray<FString> BenchProperties = { TEXT("CustomTimeDilation"), TEXT("RootComponent.bVisible") };
	Record(TEXT("record_moving_props"), true, false, BenchProperties);
	Record(TEXT("record_moving_props_changing"), true, false, BenchProperties, /*bChangeProperties=*/true);
	// An indexed path resolves through a cached FCachedPropertyPath rather than the direct walk.
	Record(TEXT("record_moving_props_indexed"), true, false, { TEXT("Tags[0]") });
	{
		// Half as many camera actors join the cubes, so indexed reads span two classes (us_per_actor counts only the cubes).
		TArray<AActor*> Cameras;
		for (int32 Index = 0; Index < ActorCount / 2; ++Index)
		{
			const FVector Location((Index % 100 - 50) * 300.0 + 150.0, (Index / 100 - 25) * 300.0, 300.0);
			AActor* const Camera = World->SpawnActor<ACameraActor>(Location, FRotator::ZeroRotator);
			Camera->Tags.Add(TEXT("Bench"));
			Cameras.Add(Camera);
		}
		Record(TEXT("record_moving_props_indexed_mixed"), true, false, { TEXT("Tags[0]") });
		for (AActor* const Camera : Cameras)
		{
			Camera->Destroy();
		}
	}
	if (ActorCount == 100)
	{
		// What a recording adds to each UE_LOG line: 1000 lines with no recording, then with one capturing logs.
		auto LogBurst = [&]() { for (int32 Line = 0; Line < 1000; ++Line) { UE_LOGF(LogTemp, Log, "PCS_BENCH log line %d", Line); } };
		Report(TEXT("log_1000_lines.no_recording"), MedianMs(3, LogBurst));
		FPlayCheckSceneRecordOptions LogOptions;
		LogOptions.Subject = TEXT("none");
		LogOptions.bWriteBinaryFile = false;
		LogOptions.bWriteJsonLines = false;
		if (Recorder->StartRecording(LogOptions).HasValue())
		{
			// A sample with no lines to drain first, so the drain's cost is what the lines add, not the actors' sampling.
			++GFrameCounter;
			World->Tick(LEVELTICK_All, 1.0f / 60.0f);
			const int32 SampleWithoutLinesUs = Recorder->GetStatus().SampleUsLast;
			Report(TEXT("log_1000_lines.recording"), MedianMs(3, LogBurst));
			++GFrameCounter;
			World->Tick(LEVELTICK_All, 1.0f / 60.0f);
			Report(TEXT("log_lines.drain_3000_into_recording"), (Recorder->GetStatus().SampleUsLast - SampleWithoutLinesUs) / 1000.0);
			(void)Recorder->StopRecording();
		}
	}

	// On demand, from the recording just made: the latest frame, and the last 30, as structs and then as registry JSON.
	FPlayCheckSceneFrames Frames;
	Ms = MedianMs(Iterations, [&]() { Frames = Recorder->GetFrames({}, {}, 1, TEXT(""), 1).StealValue(); });
	Report(TEXT("on_demand.latest_frame.struct"), Ms);
	Ms = MedianMs(ActorCount >= 5000 ? 3 : Iterations, [&]() { Frames = Recorder->GetFrames({}, {}, 1, TEXT(""), 30).StealValue(); });
	Report(TEXT("on_demand.last_30_frames.struct"), Ms);
#if WITH_TOOLSET_REGISTRY_BENCH
	Ms = MedianMs(ActorCount >= 5000 ? 3 : Iterations, [&]() { Text = PlayCheckSceneBenchmark::RegistryJson(*FPlayCheckSceneFrames::StaticStruct(), &Frames); });
	Report(TEXT("on_demand.last_30_frames.to_registry_json"), Ms, Text.Len());
#endif

	if (const TOptional<FPlayCheckSceneRecordingStatus> Status = Record(TEXT("record_moving_files"), true, true); Status.IsSet() && Status->Files.IsSet())
	{
		Report(TEXT("record_moving_files.background_json_per_frame"), Status->Files->BackgroundConvertUs / 1000.0 / RecordedFrames,
			Status->Files->JsonLinesBytes / RecordedFrames);
	}

	TEST_ASSERT_GT_INT(TEXT("walked the spawned actors"), Walked, ActorCount - 1);
	TEST_ASSERT_GT_INT(TEXT("cubes count as gameplay primitives"), WithPrimitives, ActorCount - 1);
}
