// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneRecordingTests.h"
#include "Async/Async.h"
#include "Camera/CameraActor.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceNull.h"
#include "Misc/Paths.h"
#include "ModularTestSuite.h"
#include "PlayCheckSceneLogCapture.h"
#include "PlayCheckSceneRecorder.h"
#include "PlayCheckSceneSnapshot.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSceneRecordingTests)

// A category other than LogTemp, for the log category filter.
DEFINE_LOG_CATEGORY_STATIC(LogPlayCheckSceneTestOther, Log, All);

FString UPlayCheckSceneRecordingTestBase::GetTags_Implementation() const
{
	return TEXT("[PlayCheck][PlayCheckScene][Recording]");
}

void UPlayCheckSceneRecordingTestBase::Teardown_Implementation(UModularTestSuite* Suite)
{
	// The suite's world, and so its recorder, outlives the test.
	if (UPlayCheckSceneRecorder* const Recorder = GetRecorder(Suite); Recorder != nullptr && Recorder->IsRecording())
	{
		(void)Recorder->StopRecording();
	}
	Movers.Reset();
	Super::Teardown_Implementation(Suite);
}

UPlayCheckSceneRecorder* UPlayCheckSceneRecordingTestBase::GetRecorder(UModularTestSuite* Suite) const
{
	UWorld* const World = Suite->GetTestWorld();
	return World != nullptr ? World->GetSubsystem<UPlayCheckSceneRecorder>() : nullptr;
}

AActor* UPlayCheckSceneRecordingTestBase::SpawnMover(UModularTestSuite* Suite, const TCHAR* Name, const FVector& Location, const FVector& Velocity, const TArray<FName>& Tags)
{
	AActor* const Actor = Spawn(Suite, Name, Location, Tags);
	if (Actor != nullptr)
	{
		Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
		Movers.Add({ Actor, Velocity });
	}
	return Actor;
}

void UPlayCheckSceneRecordingTestBase::TickWorld(UModularTestSuite* Suite, const int32 Frames, const float DeltaSeconds)
{
	UWorld* const World = Suite->GetTestWorld();
	for (int32 Frame = 0; Frame < Frames; ++Frame)
	{
		// Movers are moved here, before the tick, with the velocity a movement component would report: the transient
		// world runs no component ticks, and the recorder only reads location and velocity.
		for (const FMover& Mover : Movers)
		{
			if (IsValid(Mover.Actor))
			{
				Mover.Actor->SetActorLocation(Mover.Actor->GetActorLocation() + Mover.Velocity * DeltaSeconds);
				Mover.Actor->GetRootComponent()->ComponentVelocity = Mover.Velocity;
			}
		}
		++GFrameCounter;
		World->Tick(LEVELTICK_All, DeltaSeconds);
	}
}

bool UPlayCheckSceneRecordingTestBase::Start(UModularTestSuite* Suite, const FPlayCheckSceneRecordOptions& Options)
{
	UPlayCheckSceneRecorder* const Recorder = GetRecorder(Suite);
	if (Recorder == nullptr)
	{
		AddError(TEXT("the test world has no scene recorder"));
		return false;
	}
	TValueOrError<FPlayCheckSceneRecordingStatus, FString> Started = Recorder->StartRecording(Options);
	if (Started.HasError())
	{
		AddError(FString::Printf(TEXT("could not start recording: %s"), *Started.GetError()));
		return false;
	}
	return true;
}

FPlayCheckSceneRecordingStatus UPlayCheckSceneRecordingTestBase::Stop(UModularTestSuite* Suite)
{
	TValueOrError<FPlayCheckSceneRecordingStatus, FString> Stopped = GetRecorder(Suite)->StopRecording();
	if (Stopped.HasError())
	{
		AddError(FString::Printf(TEXT("could not stop recording: %s"), *Stopped.GetError()));
		return FPlayCheckSceneRecordingStatus();
	}
	return Stopped.StealValue();
}

FPlayCheckSceneFrames UPlayCheckSceneRecordingTestBase::Frames(UModularTestSuite* Suite, const TOptional<int64> FromFrame, const TOptional<int64> ToFrame, const int32 Every,
	const FString& NamePattern, const int32 MaxFrames)
{
	TValueOrError<FPlayCheckSceneFrames, FString> Result = GetRecorder(Suite)->GetFrames(FromFrame, ToFrame, Every, NamePattern, MaxFrames);
	if (Result.HasError())
	{
		AddError(FString::Printf(TEXT("GetFrames failed: %s"), *Result.GetError()));
		return FPlayCheckSceneFrames();
	}
	return Result.StealValue();
}

const FPlayCheckSceneFrameActor* UPlayCheckSceneRecordingTestBase::FrameActor(const FPlayCheckSceneFrame& Frame, const FString& Name)
{
	return Frame.Actors.FindByPredicate([&Name](const FPlayCheckSceneFrameActor& Actor) { return Actor.Name == Name; });
}

FPlayCheckSceneRecordOptions UPlayCheckSceneRecordingTestBase::InMemory(const TCHAR* Subject)
{
	FPlayCheckSceneRecordOptions Options;
	Options.Subject = Subject;
	Options.bWriteBinaryFile = false;
	Options.bWriteJsonLines = false;
	return Options;
}

void UPlayCheckSceneTest_RecordsMovingActor::RunTest_Implementation(UModularTestSuite* Suite)
{
	SpawnMover(Suite, TEXT("Mover"), FVector(0.0, 0.0, 1000.0), FVector(200.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Still"), FVector(500.0, 300.0, 1000.0));
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, InMemory(TEXT("point:0,0,1000"))));
	TickWorld(Suite, 30);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_ASSERT_EQUAL_INT(TEXT("one frame per tick"), static_cast<int32>(Status.Frames), 30);
	TEST_ASSERT_EQUAL_INT(TEXT("two actors tracked"), Status.ActorsTracked, 2);

	const FPlayCheckSceneFrames Recorded = Frames(Suite);
	TEST_REQUIRE_EQUAL_INT(TEXT("30 frames read back"), Recorded.Frames.Num(), 30);
	int64 LastTime = -1;
	int64 LastFrame = -1;
	bool bMonotonic = true;
	for (const FPlayCheckSceneFrame& Frame : Recorded.Frames)
	{
		bMonotonic &= Frame.WorldTimeMs > LastTime && Frame.Frame > LastFrame;
		LastTime = Frame.WorldTimeMs;
		LastFrame = Frame.Frame;
		const FPlayCheckSceneFrameActor* const Still = FrameActor(Frame, TEXT("Still"));
		bMonotonic &= Still != nullptr && FMath::IsNearlyEqual(Still->Location.X, 500.0, 0.5);
	}
	TEST_ASSERT_TRUE(TEXT("frames advance in frame number and time, and the still actor stays put in every one"), bMonotonic);

	const FPlayCheckSceneFrame& Last = Recorded.Frames.Last();
	const FPlayCheckSceneFrameActor* const Mover = FrameActor(Last, TEXT("Mover"));
	TEST_REQUIRE_TRUE(TEXT("mover in the last frame"), Mover != nullptr && Mover->Velocity.IsSet());
	// 30 ticks of 1/30 s at 200 cm/s.
	AssertEqual_Float(TEXT("mover travelled 200 cm in a second"), Mover->Location.X, 200.0f, 1.0f);
	AssertEqual_Float(TEXT("mover velocity"), Mover->Velocity->X, 200.0f, 0.5f);
	TEST_ASSERT_EQUAL_INT(TEXT("mover distance from the subject"), Mover->Distance.Get(-1), 200);
	TEST_ASSERT_TRUE(TEXT("mover is ahead of the subject"), Mover->Direction.Get(EPlayCheckSceneDirection::Behind) == EPlayCheckSceneDirection::Ahead);
	const FPlayCheckSceneFrameActor* const Still = FrameActor(Last, TEXT("Still"));
	TEST_ASSERT_TRUE(TEXT("the still actor reports zero velocity and speed, not none"), Still != nullptr && Still->Velocity.IsSet()
		&& Still->Velocity->IsZero() && Still->Speed.Get(-1) == 0);
}

void UPlayCheckSceneTest_FindsWhenSomethingHappened::RunTest_Implementation(UModularTestSuite* Suite)
{
	// 600 cm/s at 30 frames a second is 20 cm a frame, so the mover reaches the 500 cm line on the 25th frame.
	SpawnMover(Suite, TEXT("Runner"), FVector(0.0, 0.0, 1000.0), FVector(600.0, 0.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, InMemory()));
	TickWorld(Suite, 40);
	Stop(Suite);

	const TArray<FPlayCheckSceneFrame> FrameList = Frames(Suite).Frames;
	TEST_REQUIRE_EQUAL_INT(TEXT("40 frames"), FrameList.Num(), 40);
	int32 Crossing = INDEX_NONE;
	for (int32 Index = 0; Index < FrameList.Num() && Crossing == INDEX_NONE; ++Index)
	{
		const FPlayCheckSceneFrameActor* const Runner = FrameActor(FrameList[Index], TEXT("Runner"));
		if (Runner != nullptr && Runner->Location.X >= 500.0 - 0.5)
		{
			Crossing = Index;
		}
	}
	TEST_ASSERT_EQUAL_INT(TEXT("crosses on the 25th frame"), Crossing, 24);
	if (Crossing != INDEX_NONE)
	{
		TEST_ASSERT_EQUAL_INT(TEXT("its engine frame is 24 after the first"), static_cast<int32>(FrameList[Crossing].Frame - FrameList[0].Frame), 24);
		TEST_ASSERT_EQUAL_INT(TEXT("and its world time 800 ms after the first"), static_cast<int32>(FrameList[Crossing].WorldTimeMs - FrameList[0].WorldTimeMs), 800);
	}
	// Reading a window by frame number returns just that window.
	const FPlayCheckSceneFrames Window = Frames(Suite, FrameList[0].Frame + 20, FrameList[0].Frame + 29, 1, TEXT("Runner"));
	TEST_ASSERT_EQUAL_INT(TEXT("frames 20..29 of the recording"), Window.Frames.Num(), 10);
}

void UPlayCheckSceneTest_WritesOnlyWhatMoved::RunTest_Implementation(UModularTestSuite* Suite)
{
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Spawn(Suite, *FString::Printf(TEXT("Crate_%d"), Index), FVector(300.0 * Index, 2000.0, 0.0));
	}
	SpawnMover(Suite, TEXT("Mover"), FVector(0.0, 0.0, 1000.0), FVector(100.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options = InMemory();
	Options.KeyframeEveryNSamples = 10;
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 30);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	// Keyframes at samples 0, 10 and 20 write all 21 actors; the other 27 frames write only the mover.
	TEST_ASSERT_EQUAL_INT(TEXT("samples written"), static_cast<int32>(Status.SamplesWritten), 3 * 21 + 27);

	const TArray<FPlayCheckSceneFrame> FrameList = Frames(Suite).Frames;
	TEST_REQUIRE_EQUAL_INT(TEXT("30 frames"), FrameList.Num(), 30);
	TEST_ASSERT_TRUE(TEXT("every frame still reads back all 21 actors"),
		!FrameList.ContainsByPredicate([](const FPlayCheckSceneFrame& Frame) { return Frame.Actors.Num() != 21; }));
	const FPlayCheckSceneFrameActor* const Crate = FrameActor(FrameList[15], TEXT("Crate_7"));
	TEST_ASSERT_TRUE(TEXT("a still crate between keyframes keeps its place"), Crate != nullptr && FMath::IsNearlyEqual(Crate->Location.X, 2100.0, 0.5));
}

void UPlayCheckSceneTest_SeeksFromKeyframe::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Still"), FVector(700.0, 0.0, 0.0));
	SpawnMover(Suite, TEXT("Mover"), FVector(0.0, 0.0, 1000.0), FVector(300.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options = InMemory();
	Options.KeyframeEveryNSamples = 10;
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 100);
	Stop(Suite);

	const FPlayCheckSceneFrames Latest = Frames(Suite, {}, {}, 1, TEXT(""), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("the latest frame only"), Latest.Frames.Num(), 1);
	// The latest frame is sample 99; the keyframe before it is sample 90, so only ten frames are decoded.
	TEST_ASSERT_EQUAL_INT(TEXT("decoded from the keyframe before it"), static_cast<int32>(Latest.Stats.FramesDecoded), 10);
	TEST_ASSERT_EQUAL_INT(TEXT("100 frames in the recording"), static_cast<int32>(Latest.Stats.FramesInRecording), 100);
	const FPlayCheckSceneFrameActor* const Still = FrameActor(Latest.Frames[0], TEXT("Still"));
	const FPlayCheckSceneFrameActor* const Mover = FrameActor(Latest.Frames[0], TEXT("Mover"));
	TEST_ASSERT_TRUE(TEXT("a still actor carried forward from the keyframe"), Still != nullptr && FMath::IsNearlyEqual(Still->Location.X, 700.0, 0.5));
	// 100 ticks at 10 cm a tick.
	TEST_ASSERT_TRUE(TEXT("the mover where it ended"), Mover != nullptr && FMath::IsNearlyEqual(Mover->Location.X, 1000.0, 1.0));
}

void UPlayCheckSceneTest_TracksSpawnsAndDestroys::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Early"), FVector(100.0, 0.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, InMemory()));
	TickWorld(Suite, 5);
	AActor* const Late = Spawn(Suite, TEXT("Late"), FVector(200.0, 0.0, 0.0));
	TickWorld(Suite, 5);
	Late->Destroy();
	// Spawned and destroyed between two samples: never sampled, but it existed.
	Spawn(Suite, TEXT("Brief"), FVector(300.0, 0.0, 0.0))->Destroy();
	TickWorld(Suite, 5);
	Stop(Suite);

	const FPlayCheckSceneFrames Recorded = Frames(Suite);
	TEST_REQUIRE_EQUAL_INT(TEXT("15 frames"), Recorded.Frames.Num(), 15);
	const FPlayCheckSceneRecordedActor* const LateEntry = Recorded.Actors.FindByPredicate([](const FPlayCheckSceneRecordedActor& Actor) { return Actor.Name == TEXT("Late"); });
	TEST_REQUIRE_TRUE(TEXT("the late actor is in the actor table"), LateEntry != nullptr);
	TEST_ASSERT_TRUE(TEXT("with the frame it was removed"), LateEntry->RemovedFrame.IsSet());
	TEST_ASSERT_TRUE(TEXT("absent before it spawned"), FrameActor(Recorded.Frames[4], TEXT("Late")) == nullptr);
	TEST_ASSERT_TRUE(TEXT("present while it lived"), FrameActor(Recorded.Frames[7], TEXT("Late")) != nullptr);
	TEST_ASSERT_TRUE(TEXT("gone after it was destroyed"), FrameActor(Recorded.Frames[12], TEXT("Late")) == nullptr);
	TEST_ASSERT_TRUE(TEXT("the early actor is there throughout"), FrameActor(Recorded.Frames[14], TEXT("Early")) != nullptr);
	const FPlayCheckSceneRecordedActor* const BriefEntry = Recorded.Actors.FindByPredicate([](const FPlayCheckSceneRecordedActor& Actor) { return Actor.Name == TEXT("Brief"); });
	TEST_REQUIRE_TRUE(TEXT("an actor destroyed before its first sample is still in the actor table"), BriefEntry != nullptr);
	TEST_ASSERT_TRUE(TEXT("with its removal"), BriefEntry->RemovedFrame.IsSet());
	TEST_ASSERT_TRUE(TEXT("and in no frame"), FrameActor(Recorded.Frames[10], TEXT("Brief")) == nullptr);
}

void UPlayCheckSceneTest_RecordsFilteredAndEveryN::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Tagged_A"), FVector(100.0, 0.0, 0.0), { TEXT("Watch") });
	Spawn(Suite, TEXT("Tagged_B"), FVector(200.0, 0.0, 0.0), { TEXT("Watch") });
	Spawn(Suite, TEXT("Untagged"), FVector(300.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options = InMemory();
	Options.Tags = { TEXT("Watch") };
	Options.EveryNFrames = 3;
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 30);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_ASSERT_EQUAL_INT(TEXT("only the tagged actors"), Status.ActorsTracked, 2);
	TEST_ASSERT_EQUAL_INT(TEXT("every third tick"), static_cast<int32>(Status.Frames), 10);
	TEST_ASSERT_TRUE(TEXT("the untagged actor is not recorded"), FrameActor(Frames(Suite).Frames[0], TEXT("Untagged")) == nullptr);

	TEST_ASSERT_EQUAL_INT(TEXT("a name filter narrows the actors in each frame"), Frames(Suite, {}, {}, 1, TEXT("/_B$/")).Frames[0].Actors.Num(), 1);
	const FPlayCheckSceneFrames LatestFour = Frames(Suite, {}, {}, 1, TEXT(""), 4);
	TEST_ASSERT_EQUAL_INT(TEXT("MaxFrames keeps the latest frames"), LatestFour.Frames.Num(), 4);
	TEST_ASSERT_TRUE(TEXT("and says it truncated"), LatestFour.Stats.bTruncated);
}

void UPlayCheckSceneTest_WritesBinaryAndJsonLines::RunTest_Implementation(UModularTestSuite* Suite)
{
	SpawnMover(Suite, TEXT("Mover"), FVector(0.0, 0.0, 1000.0), FVector(300.0, 0.0, 0.0));
	Spawn(Suite, TEXT("Still"), FVector(500.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options;
	Options.Subject = TEXT("point:0,0,0");
	Options.Name = TEXT("MTF_PlayCheckScene_Files");
	Options.bWriteBinaryFile = true;
	Options.bWriteJsonLines = true;
	// Properties exercise the hand-written JSON Lines map against the converter too.
	Options.Properties = { TEXT("CustomTimeDilation"), TEXT("RootComponent.bVisible") };
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 20);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_REQUIRE_TRUE(TEXT("files reported"), Status.Files.IsSet());
	TEST_ASSERT_FALSE(TEXT("background work is finished at stop"), Status.Files->bBackgroundBusy);

	TValueOrError<FPlayCheckSceneFrames, FString> FromFile = UE::PlayCheckScene::LoadRecordingFrames(Status.Files->BinaryPath, {}, {}, 1, TEXT(""), 1000);
	TEST_REQUIRE_FALSE(TEXT("binary file reads back"), FromFile.HasError());
	const FPlayCheckSceneFrames Memory = Frames(Suite);
	TEST_REQUIRE_EQUAL_INT(TEXT("the file holds every frame"), FromFile.GetValue().Frames.Num(), 20);
	TEST_ASSERT_EQUAL_STRING(TEXT("the file's header names the recording"), FromFile.GetValue().Recording.Name, TEXT("MTF_PlayCheckScene_Files"));
	const FPlayCheckSceneFrameActor* const FileMover = FrameActor(FromFile.GetValue().Frames.Last(), TEXT("Mover"));
	const FPlayCheckSceneFrameActor* const MemoryMover = FrameActor(Memory.Frames.Last(), TEXT("Mover"));
	TEST_ASSERT_TRUE(TEXT("the file's last frame matches the recorder's"), FileMover != nullptr && MemoryMover != nullptr && FileMover->Location == MemoryMover->Location);
	TEST_ASSERT_TRUE(TEXT("the file's frames carry the recorded properties"), FileMover != nullptr && FileMover->Properties.IsSet()
		&& FileMover->Properties->FindRef(TEXT("CustomTimeDilation")) == TEXT("1.000000") && FileMover->Properties->FindRef(TEXT("RootComponent.bVisible")) == TEXT("True"));

	TArray<FString> Lines;
	TEST_REQUIRE_TRUE(TEXT("JSON Lines file reads"), FFileHelper::LoadFileToStringArray(Lines, *Status.Files->JsonLinesPath));
	// A header line, one line per actor added, and one per frame.
	TEST_ASSERT_EQUAL_INT(TEXT("line count"), Lines.Num(), 1 + 2 + 20);
	FPlayCheckSceneRecordingInfo Header;
	TEST_ASSERT_TRUE(TEXT("the first line is the recording header"), FJsonObjectConverter::JsonObjectStringToUStruct(Lines[0], &Header) && Header.Name == TEXT("MTF_PlayCheckScene_Files"));
	// The background writer is hand-written for speed; it must write exactly what FJsonObjectConverter writes for the struct.
	TEST_ASSERT_EQUAL_STRING(TEXT("the last line is the converter's text for the same frame"), Lines.Last(), UE::PlayCheckScene::ToJson(Memory.Frames.Last()));
	FPlayCheckSceneFrame LastFrame;
	TEST_REQUIRE_TRUE(TEXT("the last line is a frame"), FJsonObjectConverter::JsonObjectStringToUStruct(Lines.Last(), &LastFrame));
	const FPlayCheckSceneFrameActor* const LineMover = FrameActor(LastFrame, TEXT("Mover"));
	TEST_REQUIRE_TRUE(TEXT("with the mover"), LineMover != nullptr);
	AssertEqual_Float(TEXT("20 ticks at 300 cm/s"), LineMover->Location.X, 200.0f, 1.0f);
}

void UPlayCheckSceneTest_FailedStartKeepsRecording::RunTest_Implementation(UModularTestSuite* Suite)
{
	SpawnMover(Suite, TEXT("Mover"), FVector(0.0, 0.0, 1000.0), FVector(300.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options;
	Options.Subject = TEXT("point:0,0,0");
	Options.Name = TEXT("MTF_PlayCheckScene_Blocked");
	TEST_REQUIRE_TRUE(TEXT("first recording started"), Start(Suite, Options));
	TickWorld(Suite, 10);
	const FPlayCheckSceneRecordingStatus First = Stop(Suite);
	TEST_REQUIRE_TRUE(TEXT("first recording wrote its file"), First.Files.IsSet() && First.Files->WriteError.IsEmpty());
	const int64 FirstSize = IFileManager::Get().FileSize(*First.Files->BinaryPath);

	// The same name again, with a directory where the JSON Lines file would be opened: the binary file opens first,
	// and must not truncate the first recording's.
	const FString Blocker = FPaths::ChangeExtension(First.Files->BinaryPath, TEXT(".jsonl.partial"));
	IFileManager::Get().MakeDirectory(*Blocker, /*Tree=*/true);
	Options.bWriteJsonLines = true;
	TValueOrError<FPlayCheckSceneRecordingStatus, FString> Failed = GetRecorder(Suite)->StartRecording(Options);
	IFileManager::Get().DeleteDirectory(*Blocker, /*RequireExists=*/false, /*Tree=*/true);
	TEST_ASSERT_TRUE(TEXT("the start fails"), Failed.HasError() && Failed.GetError().Contains(TEXT("Could not open")));
	TEST_ASSERT_FALSE(TEXT("nothing is recording"), GetRecorder(Suite)->IsRecording());
	TEST_ASSERT_EQUAL_INT(TEXT("the first recording is still readable"), Frames(Suite).Frames.Num(), 10);
	TEST_ASSERT_TRUE(TEXT("the first recording's file is untouched"), FirstSize > 0 && IFileManager::Get().FileSize(*First.Files->BinaryPath) == FirstSize);
	TEST_ASSERT_FALSE(TEXT("the failed start leaves no partial file"), IFileManager::Get().FileExists(*(First.Files->BinaryPath + TEXT(".partial"))));
}

void UPlayCheckSceneTest_ReportsFailedFileWrite::RunTest_Implementation(UModularTestSuite* Suite)
{
	SpawnMover(Suite, TEXT("Mover"), FVector(0.0, 0.0, 1000.0), FVector(300.0, 0.0, 0.0));
	// A directory where the finished file would go: writing succeeds, but the file cannot be put in place.
	FPlayCheckSceneRecordOptions Options;
	Options.Subject = TEXT("point:0,0,0");
	Options.Name = TEXT("MTF_PlayCheckScene_Unfinished");
	const FString Final = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PlayCheck"), TEXT("Scene"), TEXT("Recordings"), Options.Name + TEXT(".pcsrec")));
	const FString Partial = Final + TEXT(".partial");
	IFileManager::Get().MakeDirectory(*Final, /*Tree=*/true);
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 5);
	AddExpectedError(TEXT("recording_write_failed"), 1);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	IFileManager::Get().DeleteDirectory(*Final, /*RequireExists=*/false, /*Tree=*/true);

	TEST_REQUIRE_TRUE(TEXT("files reported"), Status.Files.IsSet());
	TEST_ASSERT_FALSE(TEXT("the status carries the write error"), Status.Files->WriteError.IsEmpty());
	TEST_ASSERT_TRUE(TEXT("and the stop reason says so"), Status.StoppedBecause.Contains(Status.Files->WriteError));
	TEST_ASSERT_TRUE(TEXT("the data is kept at the partial path"), IFileManager::Get().FileExists(*Partial));
	TValueOrError<FPlayCheckSceneFrames, FString> FromPartial = UE::PlayCheckScene::LoadRecordingFrames(Partial, {}, {}, 1, TEXT(""), 1000);
	TEST_ASSERT_TRUE(TEXT("and reads back"), FromPartial.HasValue() && FromPartial.GetValue().Frames.Num() == 5);
	IFileManager::Get().Delete(*Partial);
}

void UPlayCheckSceneTest_ConsoleSetsAnyOption::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Watched"), FVector(100.0, 0.0, 0.0), { TEXT("Watch") });
	Spawn(Suite, TEXT("Ignored"), FVector(200.0, 0.0, 0.0));
	UWorld* const World = Suite->GetTestWorld();
	FOutputDeviceNull Output;
	// MaxMemoryMB and KeyframeEveryNSamples could not be set from the console before it read the struct's fields.
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("scene.record.start Subject=none Tags=Watch KeyframeEveryNSamples=5 MaxMemoryMB=64 WriteBinaryFile=0 WriteJsonLines=0 Classes=StaticMeshActor Properties=CustomTimeDilation,RootComponent.bVisible"), Output, World);
	TEST_REQUIRE_TRUE(TEXT("the console started a recording"), GetRecorder(Suite)->IsRecording());
	TickWorld(Suite, 3);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("scene.record.stop"), Output, World);
	TEST_ASSERT_FALSE(TEXT("the console stopped it"), GetRecorder(Suite)->IsRecording());

	const FPlayCheckSceneFrames Recorded = Frames(Suite);
	const FPlayCheckSceneRecordOptions& Options = Recorded.Recording.Options;
	TEST_ASSERT_EQUAL_INT(TEXT("KeyframeEveryNSamples"), Options.KeyframeEveryNSamples, 5);
	TEST_ASSERT_EQUAL_INT(TEXT("MaxMemoryMB"), Options.MaxMemoryMB, 64);
	TEST_ASSERT_FALSE(TEXT("WriteBinaryFile, without its b"), Options.bWriteBinaryFile);
	TEST_ASSERT_TRUE(TEXT("Classes resolved from a short name"), Options.Classes.Num() == 1 && Options.Classes[0] == AStaticMeshActor::StaticClass());
	TEST_ASSERT_TRUE(TEXT("Tags"), Options.Tags.Num() == 1 && Options.Tags[0] == TEXT("Watch"));
	TEST_ASSERT_TRUE(TEXT("Properties, a list of paths"), Options.Properties == TArray<FString>({ TEXT("CustomTimeDilation"), TEXT("RootComponent.bVisible") }));
	TEST_ASSERT_EQUAL_STRING(TEXT("only the tagged actor tracked"), Recorded.Actors.Num() == 1 ? Recorded.Actors[0].Name : FString(), TEXT("Watched"));

	// A bad value is refused with nothing started.
	AddExpectedError(TEXT("MaxMemoryMB takes a whole number"), 1);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("scene.record.start MaxMemoryMB=lots"), Output, World);
	TEST_ASSERT_FALSE(TEXT("a bad value starts nothing"), GetRecorder(Suite)->IsRecording());
	// A double beyond float range would be stored as infinity and switch off movement detection.
	AddExpectedError(TEXT("PositionTolerance takes a number within float range"), 1);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("scene.record.start PositionTolerance=1000000000000000000000000000000000000000"), Output, World);
	TEST_ASSERT_FALSE(TEXT("an out-of-range float starts nothing"), GetRecorder(Suite)->IsRecording());
}

void UPlayCheckSceneTest_RecordingRefusals::RunTest_Implementation(UModularTestSuite* Suite)
{
	UPlayCheckSceneRecorder* const Recorder = GetRecorder(Suite);
	TEST_REQUIRE_TRUE(TEXT("recorder"), Recorder != nullptr);
	TEST_ASSERT_TRUE(TEXT("stop without a recording"), Recorder->StopRecording().GetError().Contains(TEXT("Not recording")));

	TValueOrError<FPlayCheckSceneRecordingStatus, FString> NoSubject = Recorder->StartRecording(InMemory(TEXT("NoSuchActor")));
	TEST_ASSERT_TRUE(TEXT("an unknown subject"), NoSubject.HasError() && NoSubject.GetError().Contains(TEXT("No actor")));

	FPlayCheckSceneRecordOptions BadEvery = InMemory();
	BadEvery.EveryNFrames = 0;
	TEST_ASSERT_TRUE(TEXT("EveryNFrames of 0"), Recorder->StartRecording(BadEvery).HasError());

	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, InMemory()));
	TValueOrError<FPlayCheckSceneRecordingStatus, FString> Twice = Recorder->StartRecording(InMemory());
	TEST_ASSERT_TRUE(TEXT("starting twice"), Twice.HasError() && Twice.GetError().Contains(TEXT("Already recording")));
	TEST_ASSERT_TRUE(TEXT("MaxFrames of 0"), Recorder->GetFrames({}, {}, 1, TEXT(""), 0).HasError());
	TEST_ASSERT_TRUE(TEXT("Every of 0"), Recorder->GetFrames({}, {}, 0, TEXT(""), 10).HasError());
	(void)Recorder->StopRecording();

	FPlayCheckSceneRecordOptions TooMany = InMemory();
	for (int32 Index = 0; Index < 65; ++Index)
	{
		TooMany.Properties.Add(FString::Printf(TEXT("Property%d"), Index));
	}
	TValueOrError<FPlayCheckSceneRecordingStatus, FString> Refused = Recorder->StartRecording(TooMany);
	TEST_ASSERT_TRUE(TEXT("more than 64 properties"), Refused.HasError() && Refused.GetError().Contains(TEXT("at most 64")));
}

void UPlayCheckSceneTest_RecordsPropertyChanges::RunTest_Implementation(UModularTestSuite* Suite)
{
	AActor* const Mover = SpawnMover(Suite, TEXT("Mover"), FVector(0.0, 0.0, 1000.0), FVector(100.0, 0.0, 0.0));
	AActor* const Owned = Spawn(Suite, TEXT("Owned"), FVector(300.0, 0.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("actors spawned"), Mover != nullptr && Owned != nullptr);
	FPlayCheckSceneRecordOptions Options = InMemory();
	Options.Properties = { TEXT("CustomTimeDilation"), TEXT(" Owner "), TEXT("CustomTimeDilation"), TEXT("NoSuchProperty") };
	Options.KeyframeEveryNSamples = 10;
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 5);
	Mover->CustomTimeDilation = 0.5f;
	Owned->SetOwner(Mover);
	TickWorld(Suite, 88);
	Mover->CustomTimeDilation = 0.25f;
	TickWorld(Suite, 7);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_ASSERT_TRUE(TEXT("a property no actor has is reported"), Status.PropertiesNotFound.IsSet() && Status.PropertiesNotFound.GetValue() == TArray<FString>({ TEXT("NoSuchProperty") }));

	auto Value = [](const FPlayCheckSceneFrame& Frame, const TCHAR* Actor, const TCHAR* Property)
	{
		const FPlayCheckSceneFrameActor* const Entry = FrameActor(Frame, Actor);
		return Entry != nullptr && Entry->Properties.IsSet() && Entry->Properties->Contains(Property) ? Entry->Properties->FindChecked(Property) : FString(TEXT("<none>"));
	};
	const FPlayCheckSceneFrames All = Frames(Suite, {}, {}, 1, TEXT(""), 1000);
	TEST_REQUIRE_EQUAL_INT(TEXT("100 frames"), All.Frames.Num(), 100);
	TEST_ASSERT_TRUE(TEXT("the header keeps each path once, trimmed"), All.Recording.Options.Properties == TArray<FString>({ TEXT("CustomTimeDilation"), TEXT("Owner"), TEXT("NoSuchProperty") }));
	TEST_ASSERT_EQUAL_STRING(TEXT("a float before it changes"), Value(All.Frames[2], TEXT("Mover"), TEXT("CustomTimeDilation")), TEXT("1.000000"));
	TEST_ASSERT_EQUAL_STRING(TEXT("carried forward after the change"), Value(All.Frames[50], TEXT("Mover"), TEXT("CustomTimeDilation")), TEXT("0.500000"));
	TEST_ASSERT_EQUAL_STRING(TEXT("after the second change"), Value(All.Frames[99], TEXT("Mover"), TEXT("CustomTimeDilation")), TEXT("0.250000"));
	TEST_ASSERT_EQUAL_STRING(TEXT("no owner reads None"), Value(All.Frames[2], TEXT("Owned"), TEXT("Owner")), TEXT("None"));
	TEST_ASSERT_TRUE(TEXT("an object property reads as the object's path"), Value(All.Frames[50], TEXT("Owned"), TEXT("Owner")).Contains(Mover->GetPathName()));
	const FPlayCheckSceneFrameActor* const MoverAt50 = FrameActor(All.Frames[50], TEXT("Mover"));
	TEST_ASSERT_TRUE(TEXT("an unknown property is left out of the actor"), MoverAt50 != nullptr && MoverAt50->Properties.IsSet() && MoverAt50->Properties->Num() == 2);

	// The latest frames decode from keyframe 90, whose Properties record holds every value, then pick up the change at 93.
	const FPlayCheckSceneFrames Latest = Frames(Suite, {}, {}, 1, TEXT(""), 3);
	TEST_REQUIRE_EQUAL_INT(TEXT("three latest frames"), Latest.Frames.Num(), 3);
	TEST_ASSERT_EQUAL_INT(TEXT("decoded from the keyframe before them"), static_cast<int32>(Latest.Stats.FramesDecoded), 10);
	TEST_ASSERT_EQUAL_STRING(TEXT("a change after the keyframe"), Value(Latest.Frames.Last(), TEXT("Mover"), TEXT("CustomTimeDilation")), TEXT("0.250000"));
	TEST_ASSERT_TRUE(TEXT("a value set long before the keyframe"), Value(Latest.Frames.Last(), TEXT("Owned"), TEXT("Owner")).Contains(Mover->GetPathName()));
	const int64 Frame92 = All.Frames[92].Frame;
	const FPlayCheckSceneFrames Window = Frames(Suite, Frame92, Frame92, 1, TEXT(""), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("one frame window"), Window.Frames.Num(), 1);
	TEST_ASSERT_EQUAL_STRING(TEXT("a window ending before the second change"), Value(Window.Frames[0], TEXT("Mover"), TEXT("CustomTimeDilation")), TEXT("0.500000"));
}

void UPlayCheckSceneTest_WritesJsonLinesByDefault::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Still"), FVector(100.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options;
	TEST_ASSERT_TRUE(TEXT("JSON Lines is on by default"), Options.bWriteJsonLines);
	Options.Subject = TEXT("none");
	Options.Name = TEXT("MTF_PlayCheckScene_DefaultFiles");
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 3);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_REQUIRE_TRUE(TEXT("files reported"), Status.Files.IsSet());
	TArray<FString> Lines;
	TEST_REQUIRE_TRUE(TEXT("the JSON Lines file exists"), !Status.Files->JsonLinesPath.IsEmpty() && FFileHelper::LoadFileToStringArray(Lines, *Status.Files->JsonLinesPath));
	// The header, one actorAdded line and three frames.
	TEST_ASSERT_EQUAL_INT(TEXT("a line per event and per frame"), Lines.Num(), 1 + 1 + 3);
	TEST_ASSERT_TRUE(TEXT("the second line is an actor event"), Lines.Num() > 1 && Lines[1].Contains(TEXT("\"event\":\"actorAdded\"")));
	TEST_ASSERT_TRUE(TEXT("a still actor's frame line has zero velocity and speed, not none"), Lines.Num() > 2
		&& Lines[2].Contains(TEXT("\"velocity\":{\"x\":0,\"y\":0,\"z\":0},\"speed\":0")));

	Options.Name = TEXT("MTF_PlayCheckScene_NoJsonLines");
	Options.bWriteJsonLines = false;
	TEST_REQUIRE_TRUE(TEXT("second recording started"), Start(Suite, Options));
	TickWorld(Suite, 3);
	const FPlayCheckSceneRecordingStatus Off = Stop(Suite);
	TEST_REQUIRE_TRUE(TEXT("files reported"), Off.Files.IsSet());
	TEST_ASSERT_TRUE(TEXT("no JSON Lines file when turned off"), Off.Files->JsonLinesPath.IsEmpty());
	TEST_ASSERT_TRUE(TEXT("the binary file is still written"), IFileManager::Get().FileExists(*Off.Files->BinaryPath));
}

void UPlayCheckSceneTest_RecordsAPropertyGoingAway::RunTest_Implementation(UModularTestSuite* Suite)
{
	AActor* const Boss = Spawn(Suite, TEXT("Boss"), FVector(0.0, 0.0, 0.0));
	AActor* const Minion = Spawn(Suite, TEXT("Minion"), FVector(300.0, 0.0, 0.0), { TEXT("Marked") });
	TEST_REQUIRE_TRUE(TEXT("actors spawned"), Boss != nullptr && Minion != nullptr);
	Minion->SetOwner(Boss);
	FPlayCheckSceneRecordOptions Options;
	Options.Subject = TEXT("none");
	Options.Name = TEXT("MTF_PlayCheckScene_PropertyGoingAway");
	Options.bWriteBinaryFile = false;
	Options.bWriteJsonLines = true;
	// A plain path through an object, and an indexed path, so both readers are covered.
	Options.Properties = { TEXT("Owner.CustomTimeDilation"), TEXT("Tags[0]") };
	Options.KeyframeEveryNSamples = 10;
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 10);
	// Both values go away exactly on sample 10, a keyframe.
	Minion->SetOwner(nullptr);
	Minion->Tags.Reset();
	TickWorld(Suite, 10);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);

	auto Has = [](const FPlayCheckSceneFrame& Frame, const TCHAR* Property)
	{
		const FPlayCheckSceneFrameActor* const Entry = FrameActor(Frame, TEXT("Minion"));
		return Entry != nullptr && Entry->Properties.IsSet() && Entry->Properties->Contains(Property);
	};
	const FPlayCheckSceneFrames All = Frames(Suite, {}, {}, 1, TEXT(""), 1000);
	TEST_REQUIRE_EQUAL_INT(TEXT("20 frames"), All.Frames.Num(), 20);
	TEST_ASSERT_TRUE(TEXT("both values before the keyframe"), Has(All.Frames[9], TEXT("Owner.CustomTimeDilation")) && Has(All.Frames[9], TEXT("Tags[0]")));
	TEST_ASSERT_FALSE(TEXT("the plain path is gone from the keyframe on, read from the start"), Has(All.Frames[10], TEXT("Owner.CustomTimeDilation")) || Has(All.Frames[15], TEXT("Owner.CustomTimeDilation")));
	TEST_ASSERT_FALSE(TEXT("the indexed path is gone from the keyframe on, read from the start"), Has(All.Frames[10], TEXT("Tags[0]")) || Has(All.Frames[15], TEXT("Tags[0]")));

	// A window that starts before the keyframe decodes from frame 0, the way the JSON Lines writer does.
	const FPlayCheckSceneFrames Window = Frames(Suite, All.Frames[5].Frame, All.Frames[15].Frame, 1, TEXT(""), 1000);
	TEST_REQUIRE_EQUAL_INT(TEXT("an 11-frame window"), Window.Frames.Num(), 11);
	TEST_ASSERT_FALSE(TEXT("a window from before the keyframe agrees"), Has(Window.Frames.Last(), TEXT("Owner.CustomTimeDilation")) || Has(Window.Frames.Last(), TEXT("Tags[0]")));

	TArray<FString> Lines;
	TEST_REQUIRE_TRUE(TEXT("JSON Lines file reads"), Status.Files.IsSet() && FFileHelper::LoadFileToStringArray(Lines, *Status.Files->JsonLinesPath));
	const FString FrameKey = FString::Printf(TEXT("{\"frame\":%lld,"), All.Frames[15].Frame);
	const FString* const Line = Lines.FindByPredicate([&FrameKey](const FString& Candidate) { return Candidate.StartsWith(FrameKey); });
	TEST_REQUIRE_TRUE(TEXT("the JSON Lines file has frame 15"), Line != nullptr);
	TEST_ASSERT_FALSE(TEXT("the JSON Lines file agrees"), Line->Contains(TEXT("Marked")) || Line->Contains(TEXT("Owner.CustomTimeDilation")));
}

void UPlayCheckSceneTest_ReadsIndexedPathsAcrossClasses::RunTest_Implementation(UModularTestSuite* Suite)
{
	// Two classes in one recording: every indexed step must resolve against each actor's own class.
	AActor* const Mesh = Spawn(Suite, TEXT("MeshTagged"), FVector(100.0, 0.0, 0.0), { TEXT("MeshTag") });
	AActor* const Camera = Spawn(Suite, TEXT("CameraTagged"), FVector(200.0, 0.0, 0.0), { TEXT("CameraTag") }, ACameraActor::StaticClass());
	TEST_REQUIRE_TRUE(TEXT("actors spawned"), Mesh != nullptr && Camera != nullptr);
	Mesh->GetRootComponent()->ComponentTags = { TEXT("MeshRoot") };
	Camera->GetRootComponent()->ComponentTags = { TEXT("CameraRoot") };
	FPlayCheckSceneRecordOptions Options = InMemory(TEXT("none"));
	Options.Properties = { TEXT("Tags[0]"), TEXT("RootComponent.ComponentTags[0]"), TEXT("Tags[1]"), TEXT("Tags[x]"), TEXT("Tags[0") };
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 4);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_ASSERT_TRUE(TEXT("past-the-end and malformed indices are reported"), Status.PropertiesNotFound.IsSet()
		&& Status.PropertiesNotFound.GetValue() == TArray<FString>({ TEXT("Tags[1]"), TEXT("Tags[x]"), TEXT("Tags[0") }));

	const FPlayCheckSceneFrames Recorded = Frames(Suite, {}, {}, 1, TEXT(""), 1000);
	TEST_REQUIRE_EQUAL_INT(TEXT("4 frames"), Recorded.Frames.Num(), 4);
	for (const FPlayCheckSceneFrame& Frame : Recorded.Frames)
	{
		const FPlayCheckSceneFrameActor* const MeshEntry = FrameActor(Frame, TEXT("MeshTagged"));
		const FPlayCheckSceneFrameActor* const CameraEntry = FrameActor(Frame, TEXT("CameraTagged"));
		TEST_REQUIRE_TRUE(TEXT("both actors in every frame, with properties"), MeshEntry != nullptr && CameraEntry != nullptr && MeshEntry->Properties.IsSet() && CameraEntry->Properties.IsSet());
		TEST_ASSERT_EQUAL_STRING(TEXT("the mesh actor's own tag"), MeshEntry->Properties->FindRef(TEXT("Tags[0]")), TEXT("MeshTag"));
		TEST_ASSERT_EQUAL_STRING(TEXT("the camera actor's own tag"), CameraEntry->Properties->FindRef(TEXT("Tags[0]")), TEXT("CameraTag"));
		TEST_ASSERT_EQUAL_STRING(TEXT("an index after an object step, mesh"), MeshEntry->Properties->FindRef(TEXT("RootComponent.ComponentTags[0]")), TEXT("MeshRoot"));
		TEST_ASSERT_EQUAL_STRING(TEXT("an index after an object step, camera"), CameraEntry->Properties->FindRef(TEXT("RootComponent.ComponentTags[0]")), TEXT("CameraRoot"));
		TEST_ASSERT_EQUAL_INT(TEXT("only the resolvable paths"), MeshEntry->Properties->Num(), 2);
	}
}

void UPlayCheckSceneTest_RecordsLogLinesOnTheTimeline::RunTest_Implementation(UModularTestSuite* Suite)
{
	SpawnMover(Suite, TEXT("Mover"), FVector(0.0, 0.0, 1000.0), FVector(100.0, 0.0, 0.0));
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, InMemory()));
	TickWorld(Suite, 3);
	// Logged between ticks: in the frame just sampled, after it was sampled.
	const int64 LoggedFrame = static_cast<int64>(GFrameCounter);
	UE_LOGF(LogTemp, Display, "PCS_LOG_MARKER game thread");
	// A thread of its own: a task waited on can run inline on the waiting thread.
	Async(EAsyncExecution::Thread, []() { UE_LOGF(LogTemp, Display, "PCS_LOG_MARKER worker thread"); }).Wait();
	TickWorld(Suite, 3);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_ASSERT_TRUE(TEXT("the status counts recorded lines"), Status.LogLines >= 2 && Status.LogLinesDropped == 0);

	TValueOrError<FPlayCheckSceneLogs, FString> Logs = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("PCS_LOG_MARKER"), EPlayCheckSceneLogVerbosity::Log, 100);
	TEST_REQUIRE_TRUE(TEXT("logs read"), Logs.HasValue());
	const TArray<FPlayCheckSceneLogEntry>& Lines = Logs.GetValue().Lines;
	TEST_REQUIRE_EQUAL_INT(TEXT("both marker lines"), Lines.Num(), 2);
	const FPlayCheckSceneLogEntry* const Game = Lines.FindByPredicate([](const FPlayCheckSceneLogEntry& Line) { return Line.Message.Contains(TEXT("game thread")); });
	const FPlayCheckSceneLogEntry* const Worker = Lines.FindByPredicate([](const FPlayCheckSceneLogEntry& Line) { return Line.Message.Contains(TEXT("worker thread")); });
	TEST_REQUIRE_TRUE(TEXT("one from each thread"), Game != nullptr && Worker != nullptr);
	TEST_ASSERT_EQUAL_STRING(TEXT("its category"), Game->Category, TEXT("LogTemp"));
	TEST_ASSERT_TRUE(TEXT("its verbosity"), Game->Verbosity == EPlayCheckSceneLogVerbosity::Display);
	TEST_ASSERT_TRUE(TEXT("the frame it was logged in"), Game->Frame == LoggedFrame && Worker->Frame == LoggedFrame);
	TEST_ASSERT_TRUE(TEXT("which thread logged it"), Game->bGameThread && !Worker->bGameThread);
	TEST_ASSERT_FALSE(TEXT("no PIE instance outside PIE"), Game->PIEInstance.IsSet());

	const FPlayCheckSceneFrames Recorded = Frames(Suite, LoggedFrame, LoggedFrame, 1, TEXT(""), 1);
	TEST_REQUIRE_EQUAL_INT(TEXT("the logged frame was recorded"), Recorded.Frames.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("the line carries that frame's world and server time"),
		Game->WorldTimeMs == Recorded.Frames[0].WorldTimeMs && Game->ServerWorldTimeMs == Recorded.Frames[0].ServerWorldTimeMs);

	// Filters.
	TEST_ASSERT_EQUAL_INT(TEXT("Warning keeps no Display line"),
		GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("PCS_LOG_MARKER"), EPlayCheckSceneLogVerbosity::Warning, 100).GetValue().Lines.Num(), 0);
	TEST_ASSERT_EQUAL_INT(TEXT("a category regex"),
		GetRecorder(Suite)->GetLogs({}, {}, TEXT("/^LogTemp$/"), TEXT("worker"), EPlayCheckSceneLogVerbosity::Log, 100).GetValue().Lines.Num(), 1);
	TEST_ASSERT_EQUAL_INT(TEXT("a frame range that excludes it"),
		GetRecorder(Suite)->GetLogs(LoggedFrame + 1, {}, TEXT(""), TEXT("PCS_LOG_MARKER"), EPlayCheckSceneLogVerbosity::Log, 100).GetValue().Lines.Num(), 0);
	const FPlayCheckSceneLogs One = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("PCS_LOG_MARKER"), EPlayCheckSceneLogVerbosity::Log, 1).GetValue();
	TEST_ASSERT_TRUE(TEXT("MaxLines keeps the latest and says it truncated"), One.Lines.Num() == 1 && One.Stats.bTruncated && One.Stats.LinesMatched == 2);
	TEST_ASSERT_TRUE(TEXT("MaxLines of 0 is refused"), GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT(""), EPlayCheckSceneLogVerbosity::Log, 0).HasError());
}

void UPlayCheckSceneTest_RecordsOnlyWantedLogLines::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Still"), FVector(100.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options = InMemory(TEXT("none"));
	Options.LogVerbosity = EPlayCheckSceneLogVerbosity::Warning;
	Options.LogCategories = TEXT("/^LogTemp$/");
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	TickWorld(Suite, 1);
	// Handed to the capture directly: a real warning would reach the test framework's own log listener too.
	UE::PlayCheckScene::FLogCapture::Get().Serialize(TEXT("PCS_WANTED warning"), ELogVerbosity::Warning, TEXT("LogTemp"));
	UE_LOGF(LogTemp, Display, "PCS_WANTED display, too verbose");
	UE_LOGF(LogPlayCheckSceneTestOther, Display, "PCS_WANTED other category");
	TickWorld(Suite, 1);
	Stop(Suite);
	const FPlayCheckSceneLogs Logs = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("PCS_WANTED"), EPlayCheckSceneLogVerbosity::Verbose, 100).GetValue();
	TEST_REQUIRE_EQUAL_INT(TEXT("only the warning in LogTemp is recorded"), Logs.Lines.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("as a warning"), Logs.Lines[0].Verbosity == EPlayCheckSceneLogVerbosity::Warning);

	FPlayCheckSceneRecordOptions Off = InMemory(TEXT("none"));
	Off.bCaptureLogs = false;
	TEST_REQUIRE_TRUE(TEXT("second recording started"), Start(Suite, Off));
	TickWorld(Suite, 1);
	UE_LOGF(LogTemp, Display, "PCS_WANTED nobody records this");
	TickWorld(Suite, 1);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_ASSERT_EQUAL_INT(TEXT("CaptureLogs off records nothing"), static_cast<int32>(Status.LogLines), 0);
}

void UPlayCheckSceneTest_LogLinesInFilesAndTimelines::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Still"), FVector(100.0, 0.0, 0.0));
	TArray<FString> Paths;
	TArray<FString> JsonLinesPaths;
	for (const TCHAR* const Name : { TEXT("MTF_PlayCheckScene_LogsA"), TEXT("MTF_PlayCheckScene_LogsB") })
	{
		FPlayCheckSceneRecordOptions Options;
		Options.Subject = TEXT("none");
		Options.Name = Name;
		TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
		TickWorld(Suite, 2);
		UE_LOGF(LogTemp, Display, "PCS_FILE_MARKER from %ls", Name);
		TickWorld(Suite, 2);
		const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
		TEST_REQUIRE_TRUE(TEXT("files reported"), Status.Files.IsSet());
		Paths.Add(Status.Files->BinaryPath);
		JsonLinesPaths.Add(Status.Files->JsonLinesPath);
	}

	const FPlayCheckSceneLogs Live = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("PCS_FILE_MARKER"), EPlayCheckSceneLogVerbosity::Log, 10).GetValue();
	TValueOrError<FPlayCheckSceneLogs, FString> FromFile = UE::PlayCheckScene::LoadRecordingLogs(Paths[1], {}, {}, TEXT(""), TEXT("PCS_FILE_MARKER"), EPlayCheckSceneLogVerbosity::Log, 10);
	TEST_REQUIRE_TRUE(TEXT("the file's lines read"), FromFile.HasValue() && FromFile.GetValue().Lines.Num() == 1 && Live.Lines.Num() == 1);
	TEST_ASSERT_EQUAL_STRING(TEXT("the file's line is the live line"), UE::PlayCheckScene::ToJson(FromFile.GetValue().Lines[0]), UE::PlayCheckScene::ToJson(Live.Lines[0]));

	TArray<FString> Lines;
	TEST_REQUIRE_TRUE(TEXT("JSON Lines file reads"), FFileHelper::LoadFileToStringArray(Lines, *JsonLinesPaths[1]));
	const FString* const LogLine = Lines.FindByPredicate([](const FString& Line) { return Line.Contains(TEXT("PCS_FILE_MARKER")); });
	TEST_REQUIRE_TRUE(TEXT("the JSON Lines file has the line"), LogLine != nullptr);
	FPlayCheckSceneLogEvent Event;
	TEST_ASSERT_TRUE(TEXT("as a log event"), FJsonObjectConverter::JsonObjectStringToUStruct(*LogLine, &Event) && Event.Event == TEXT("log") && Event.Log.Frame == Live.Lines[0].Frame);

	TValueOrError<FPlayCheckSceneTimeline, FString> Timeline = UE::PlayCheckScene::MergeRecordingLogs(Paths, {}, {}, TEXT(""), TEXT("PCS_FILE_MARKER"), EPlayCheckSceneLogVerbosity::Log, 10);
	TEST_REQUIRE_TRUE(TEXT("timeline merged"), Timeline.HasValue() && Timeline.GetValue().Lines.Num() == 2 && Timeline.GetValue().Sources.Num() == 2);
	const FPlayCheckSceneTimeline& Merged = Timeline.GetValue();
	TEST_ASSERT_TRUE(TEXT("ordered by server time, each naming its recording"), Merged.Lines[0].Source.Get(-1) == 0 && Merged.Lines[1].Source.Get(-1) == 1
		&& Merged.Lines[0].ServerWorldTimeMs <= Merged.Lines[1].ServerWorldTimeMs && Merged.Lines[0].Message.Contains(TEXT("LogsA")));
	TEST_ASSERT_EQUAL_STRING(TEXT("sources name their files"), Merged.Sources[1].Path, Paths[1]);
	const int64 SecondTime = Merged.Lines[1].ServerWorldTimeMs;
	TEST_ASSERT_EQUAL_INT(TEXT("a server time range"),
		UE::PlayCheckScene::MergeRecordingLogs(Paths, SecondTime, {}, TEXT(""), TEXT("PCS_FILE_MARKER"), EPlayCheckSceneLogVerbosity::Log, 10).GetValue().Lines.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("a missing file is refused"),
		UE::PlayCheckScene::MergeRecordingLogs({ Paths[0], TEXT("D:/NoSuchRecording.pcsrec") }, {}, {}, TEXT(""), TEXT(""), EPlayCheckSceneLogVerbosity::Log, 10).HasError());
}

void UPlayCheckSceneTest_RoutesLogLinesByPIEWorld::RunTest_Implementation(UModularTestSuite* Suite)
{
	// Under multiplayer PIE each world ticks with its own play-in-editor ID set; a recording takes the lines logged
	// while its own world ticked, and lines logged outside any world, but not another world's.
	Spawn(Suite, TEXT("Still"), FVector(100.0, 0.0, 0.0));
	UPackage* const Package = Suite->GetTestWorld()->GetOutermost();
	const int32 PreviousPackageInstance = Package->GetPIEInstanceID();
	Package->SetPIEInstanceID(1);
	const bool bStarted = Start(Suite, InMemory(TEXT("none")));
	Package->SetPIEInstanceID(PreviousPackageInstance);
	TEST_REQUIRE_TRUE(TEXT("recording started as PIE world 1"), bStarted);
	TickWorld(Suite, 1);
	const int32 PreviousPlayInEditorID = UE::GetPlayInEditorID();
	UE::SetPlayInEditorID(1);
	UE_LOGF(LogTemp, Display, "PCS_ROUTE this world");
	UE::SetPlayInEditorID(2);
	UE_LOGF(LogTemp, Display, "PCS_ROUTE another world");
	UE::SetPlayInEditorID(INDEX_NONE);
	UE_LOGF(LogTemp, Display, "PCS_ROUTE no world");
	UE::SetPlayInEditorID(PreviousPlayInEditorID);
	TickWorld(Suite, 1);
	Stop(Suite);

	const FPlayCheckSceneLogs Logs = GetRecorder(Suite)->GetLogs({}, {}, TEXT(""), TEXT("PCS_ROUTE"), EPlayCheckSceneLogVerbosity::Log, 100).GetValue();
	TEST_REQUIRE_EQUAL_INT(TEXT("this world's line and the line from no world"), Logs.Lines.Num(), 2);
	TEST_ASSERT_TRUE(TEXT("this world's line, with its PIE instance"), Logs.Lines[0].Message.Contains(TEXT("this world")) && Logs.Lines[0].PIEInstance.Get(-1) == 1);
	TEST_ASSERT_TRUE(TEXT("the line from no world, with none"), Logs.Lines[1].Message.Contains(TEXT("no world")) && !Logs.Lines[1].PIEInstance.IsSet());
}

void UPlayCheckSceneTest_ReportsStartAndPropertiesNotFound::RunTest_Implementation(UModularTestSuite* Suite)
{
	Spawn(Suite, TEXT("Crate"), FVector(100.0, 0.0, 0.0));
	FPlayCheckSceneRecordOptions Options = InMemory();
	Options.Properties = { TEXT("CustomTimeDilation") };
	const int64 FrameAtStart = static_cast<int64>(GFrameCounter);
	TEST_REQUIRE_TRUE(TEXT("recording started"), Start(Suite, Options));
	const FPlayCheckSceneRecordingStatus Started = GetRecorder(Suite)->GetStatus();
	TEST_ASSERT_EQUAL_INT(TEXT("no frames yet"), static_cast<int32>(Started.Frames), 0);
	TEST_ASSERT_TRUE(TEXT("before any sample, the start frame is the frame recording started on, not 0"), Started.StartFrame == FrameAtStart && Started.StartFrame > 0);
	TEST_ASSERT_FALSE(TEXT("nothing to judge properties by yet"), Started.PropertiesNotFound.IsSet());

	TickWorld(Suite, 2);
	const FPlayCheckSceneRecordingStatus Status = Stop(Suite);
	TEST_ASSERT_TRUE(TEXT("every property found: set and empty"), Status.PropertiesNotFound.IsSet() && Status.PropertiesNotFound->IsEmpty());
	TEST_ASSERT_TRUE(TEXT("the start frame is then the first sample's"), Status.StartFrame > FrameAtStart);

	// Without Properties, nothing is reported.
	TEST_REQUIRE_TRUE(TEXT("second recording started"), Start(Suite, InMemory()));
	TickWorld(Suite, 2);
	TEST_ASSERT_FALSE(TEXT("not asked, not reported"), Stop(Suite).PropertiesNotFound.IsSet());
}
