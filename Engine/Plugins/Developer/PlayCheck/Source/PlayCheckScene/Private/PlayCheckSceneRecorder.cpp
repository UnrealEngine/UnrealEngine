// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneRecorder.h"
#include "Algo/StableSort.h"
#include "FXSystemAsset.h"
#include "FXSystemComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "PlayCheckSceneEffects.h"
#include "PlayCheckSceneLogCapture.h"
#include "PlayCheckSceneRecording.h"
#include "PlayCheckSceneSnapshot.h"
#include "Serialization/MemoryReader.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSceneRecorder)

namespace UE::PlayCheckScene::Private
{
	// A chunk is sealed and handed to the background writer once it holds this much.
	constexpr int32 ChunkBytes = 256 * 1024;

	// More would only make every frame's Properties record long; the format allows 65536.
	constexpr int32 MaxRecordedProperties = 64;

	/** Where a LogLine record is: a sealed chunk's index (or Chunks.Num() for the one being written) and the offset in it. */
	struct FLogRecordRef
	{
		int32 Chunk = 0;
		int32 Offset = 0;
	};

	struct FTrackedActor
	{
		TWeakObjectPtr<AActor> Actor;
		uint32 Id = 0;
		FSampleRecord Last;
		bool bWritten = false;
		// The last value written for each of the recording's properties.
		TArray<TOptional<FString>> LastProperties;
	};

	// Files are written under this suffix and renamed to their final path only once complete, so starting a
	// recording never truncates an earlier recording's file and a failed write never looks like a finished one.
	const TCHAR* const PartialSuffix = TEXT(".partial");

	// Everything the background pipe touches, shared with its tasks. Only pipe tasks use the files and the reader;
	// the game thread reads the atomics and the error for status.
	struct FBackground
	{
		TUniquePtr<FArchive> Binary;
		TUniquePtr<FArchive> JsonLines;
		FRecordingReader Reader;
		FString BinaryPath;
		FString JsonLinesPath;
		std::atomic<int64> BinaryBytes{ 0 };
		std::atomic<int64> JsonLinesBytes{ 0 };
		std::atomic<int64> ConvertMicroseconds{ 0 };
		FString PendingLines;

		void WriteLine(const FString& Line)
		{
			PendingLines += Line;
			PendingLines += TEXT('\n');
		}

		void Write(const TArray<uint8>& Chunk)
		{
			if (Binary)
			{
				Binary->Serialize(const_cast<uint8*>(Chunk.GetData()), Chunk.Num());
				if (Succeeded(Binary, BinaryPath))
				{
					BinaryBytes += Chunk.Num();
				}
			}
			if (JsonLines)
			{
				const double Start = FPlatformTime::Seconds();
				Reader.Feed(Chunk);
				FlushLines();
				ConvertMicroseconds += static_cast<int64>((FPlatformTime::Seconds() - Start) * 1.0e6);
			}
		}

		void FlushLines()
		{
			const FTCHARToUTF8 Utf8(*PendingLines);
			JsonLines->Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Utf8.Length());
			if (Succeeded(JsonLines, JsonLinesPath))
			{
				JsonLinesBytes += Utf8.Length();
			}
			PendingLines.Reset();
		}

		// Flushes and closes each file, then moves it to its final path; a file that failed stays at .partial.
		void Close()
		{
			Finish(Binary, BinaryPath);
			Finish(JsonLines, JsonLinesPath);
		}

		void SetError(const FString& Message)
		{
			FScopeLock Lock(&ErrorLock);
			if (Error.IsEmpty())
			{
				Error = Message;
			}
		}

		FString GetError() const
		{
			FScopeLock Lock(&ErrorLock);
			return Error;
		}

	private:
		mutable FCriticalSection ErrorLock;
		FString Error;

		// After a write: on an archive error, records it and stops writing that file.
		bool Succeeded(TUniquePtr<FArchive>& File, const FString& Path)
		{
			if (!File->IsError())
			{
				return true;
			}
			SetError(FString::Printf(TEXT("Writing '%s%s' failed; the file is incomplete."), *Path, PartialSuffix));
			File.Reset();
			return false;
		}

		void Finish(TUniquePtr<FArchive>& File, const FString& Path)
		{
			if (!File)
			{
				return;
			}
			const bool bClosed = File->Close();
			File.Reset();
			if (!bClosed)
			{
				SetError(FString::Printf(TEXT("Finishing '%s%s' failed; the file is incomplete."), *Path, PartialSuffix));
			}
			else if (!IFileManager::Get().Move(*Path, *(Path + PartialSuffix), /*bReplace=*/true, /*bEvenIfReadOnly=*/false, /*bAttributes=*/false, /*bDoNotRetryOrError=*/true))
			{
				SetError(FString::Printf(TEXT("Could not rename '%s%s' to '%s'; the complete file is at the first path."), *Path, PartialSuffix, *Path));
			}
		}
	};

	enum class ESubjectMode : uint8
	{
		None,
		Fixed,
		// player, player:N and camera: re-resolved every frame, so a respawned pawn is followed.
		Player,
		Actor,
	};

	struct FRecorderState
	{
		FPlayCheckSceneRecordOptions Options;
		FPlayCheckSceneRecordingInfo Info;
		bool bRecording = false;
		FString StopReason;

		ESubjectMode SubjectMode = ESubjectMode::None;
		TWeakObjectPtr<const AActor> SubjectActor;
		FVector FixedLocation = FVector::ZeroVector;
		double FixedYaw = 0.0;

		TOptional<FActorFilter> Filter;
		TOptional<FPropertyReader> PropertyReader;
		// With CaptureLogs: this recording's share of the log, and where each line it recorded is in the chunks (the
		// lines themselves are only there, so they count towards MaxMemoryMB once).
		TSharedPtr<FLogSubscription> LogSubscription;
		TArray<FLogRecordRef> LogIndex;
		// Each category's name, made once, for the records.
		TMap<FName, FString> CategoryNames;
		int64 LogLinesDropped = 0;
		// The last sample's frame and times: a line logged in that frame after it was sampled takes its times.
		bool bSampled = false;
		uint64 LastSampleFrame = 0;
		double LastSampleWorldSeconds = 0.0;
		double LastSampleServerWorldSeconds = 0.0;
		TArray<FPropertyRecord> PropertyScratch;
		// With RecordEffects, checked every tick: every effect seen to start, and the ones playing at the last check by
		// component, each with its index in Effects and the asset it plays. A pooled component that stops and plays again,
		// or switches asset, is a new entry. EffectBytes is what Effects holds, which counts towards MaxMemoryMB.
		struct FPlayingEffect
		{
			int32 Index = INDEX_NONE;
			FObjectKey Asset;
		};
		TArray<FPlayCheckSceneRecordedEffect> Effects;
		TMap<FObjectKey, FPlayingEffect> PlayingEffects;
		TSet<FObjectKey> EffectScratch;
		int64 EffectBytes = 0;
		TArray<FTrackedActor> Tracked;
		TSet<FObjectKey> Seen;
		TArray<TWeakObjectPtr<AActor>> PendingSpawns;
		uint32 NextId = 1;

		// Every record ever written stays here, sealed chunk by chunk, so any frame can be read back; Index points at
		// each frame record and Actors holds the actor table, so a read can start at a keyframe.
		TArray<uint8> Current;
		TArray<TSharedRef<const TArray<uint8>>> Chunks;
		int64 SealedBytes = 0;
		TArray<FFrameIndexEntry> Index;
		TMap<uint32, FPlayCheckSceneRecordedActor> Actors;
		TArray<FSampleRecord> Scratch;

		int64 TicksSeen = 0;
		int64 SamplesWritten = 0;
		int32 ActorsRemoved = 0;
		double SampleSecondsTotal = 0.0;
		double SampleSecondsMax = 0.0;
		double SampleSecondsLast = 0.0;

		TSharedPtr<FBackground> Background;
		FDelegateHandle PostTickHandle;
		FDelegateHandle SpawnHandle;
		FDelegateHandle DestroyHandle;
		FDelegateHandle LevelAddedHandle;
		TWeakObjectPtr<UWorld> World;
	};

	namespace
	{
		void Track(FRecorderState& State, AActor& Actor, const EPlayCheckSceneKind Kind)
		{
			FTrackedActor& Tracked = State.Tracked.AddDefaulted_GetRef();
			Tracked.Actor = &Actor;
			Tracked.Id = State.NextId++;
			FPlayCheckSceneRecordedActor& Recorded = State.Actors.Add(Tracked.Id);
			Recorded.Id = static_cast<int32>(Tracked.Id);
			Recorded.Name = Actor.GetActorNameOrLabel();
			Recorded.ObjectName = Actor.GetName();
			Recorded.Class = ClassDisplayName(*Actor.GetClass());
			Recorded.Kind = Kind;
			Recorded.AddedFrame = static_cast<int64>(GFrameCounter);
			WriteActorAdded(State.Current, GFrameCounter, Tracked.Id, Recorded.Name, Recorded.Class, Kind, Recorded.ObjectName);
		}

		void TrackIfWanted(FRecorderState& State, AActor& Actor)
		{
			if (Actor.IsEditorOnly() || Actor.GetRootComponent() == nullptr)
			{
				return;
			}
			const EPlayCheckSceneKind Kind = ClassifyKind(Actor);
			bool bSkippedAsEnvironment = false;
			if (State.Filter->Matches(Actor, Kind, bSkippedAsEnvironment))
			{
				Track(State, Actor, Kind);
			}
		}

		bool Moved(const FSampleRecord& A, const FSampleRecord& B, const FPlayCheckSceneRecordOptions& Options)
		{
			return !A.Location.Equals(B.Location, Options.PositionTolerance) || !A.Rotation.Equals(B.Rotation, Options.RotationTolerance)
				|| !A.Velocity.Equals(B.Velocity, Options.VelocityTolerance);
		}

		TUniquePtr<FArchive> CreateWriter(const FString& Path)
		{
			// CreateFileWriter makes the directory tree.
			return TUniquePtr<FArchive>(IFileManager::Get().CreateFileWriter(*Path));
		}

		// Opens the files a recording writes, at their .partial paths, before anything about the current recording changes.
		TValueOrError<TSharedRef<FBackground>, FString> OpenBackground(const FPlayCheckSceneRecordOptions& Options, const FPlayCheckSceneRecordingInfo& Info)
		{
			TSharedRef<FBackground> Background = MakeShared<FBackground>();
			const FString Base = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PlayCheck"), TEXT("Scene"), TEXT("Recordings"), Info.Name));
			const auto Open = [&Background, &Base](TUniquePtr<FArchive>& File, FString& Path, const TCHAR* const Extension) -> TValueOrError<void, FString>
			{
				Path = Base + Extension;
				File = CreateWriter(Path + PartialSuffix);
				if (File)
				{
					return MakeValue();
				}
				// Drop whatever opened before this one, so a failed start leaves nothing behind.
				Background->Binary.Reset();
				Background->JsonLines.Reset();
				IFileManager::Get().Delete(*(Background->BinaryPath + PartialSuffix), /*RequireExists=*/false, /*EvenReadOnly=*/false, /*Quiet=*/true);
				return MakeError(FString::Printf(TEXT("Could not open '%s%s' for writing."), *Path, PartialSuffix));
			};
			if (Options.bWriteBinaryFile)
			{
				TValueOrError<void, FString> Opened = Open(Background->Binary, Background->BinaryPath, TEXT(".pcsrec"));
				if (Opened.HasError())
				{
					return MakeError(Opened.StealError());
				}
			}
			if (Options.bWriteJsonLines)
			{
				TValueOrError<void, FString> Opened = Open(Background->JsonLines, Background->JsonLinesPath, TEXT(".jsonl"));
				if (Opened.HasError())
				{
					return MakeError(Opened.StealError());
				}
			}
			if (Background->Binary)
			{
				WriteFileHeader(*Background->Binary, Info);
				Background->BinaryBytes = Background->Binary->Tell();
			}
			if (Background->JsonLines)
			{
				// The first line is the recording header; then one line per actor event and per frame.
				FBackground* const Raw = &Background.Get();
				Raw->WriteLine(ToJson(Info));
				Raw->FlushLines();
				Background->Reader.OnActorEvent = [Raw](const FPlayCheckSceneRecordedActor& Actor, const bool bAdded)
				{
					FPlayCheckSceneRecordingEvent Event;
					Event.Event = bAdded ? TEXT("actorAdded") : TEXT("actorRemoved");
					Event.Actor = Actor;
					Raw->WriteLine(ToJson(Event));
				};
				Background->Reader.OnLogLine = [Raw](const FPlayCheckSceneLogEntry& Line)
				{
					FPlayCheckSceneLogEvent Event;
					Event.Log = Line;
					Raw->WriteLine(ToJson(Event));
				};
				Background->Reader.bForgetEndedEffects = true;
				Background->Reader.OnEffect = [Raw](const FPlayCheckSceneRecordedEffect& Effect, const bool bStarted, const uint64 Frame)
				{
					FPlayCheckSceneEffectEvent Event;
					Event.Event = bStarted ? TEXT("effectStarted") : TEXT("effectEnded");
					Event.Frame = static_cast<int64>(Frame);
					Event.Effect = Effect;
					Raw->WriteLine(ToJson(Event));
				};
				Background->Reader.OnFrame = [Raw, PropertyNames = Info.Options.Properties](const FFrameHeader& Header, const TMap<uint32, FSampleRecord>& Samples)
				{
					Raw->WriteLine(FrameToJsonLine(MakeFrame(Header, Samples, Raw->Reader.GetActors(), FNamePattern(FString()), Raw->Reader.GetProperties(), PropertyNames)));
				};
			}
			return MakeValue(Background);
		}
	}
}

using namespace UE::PlayCheckScene;
using namespace UE::PlayCheckScene::Private;

UPlayCheckSceneRecorder::UPlayCheckSceneRecorder() = default;

UPlayCheckSceneRecorder::~UPlayCheckSceneRecorder()
{
	Pipe.WaitUntilEmpty();
}

void UPlayCheckSceneRecorder::Deinitialize()
{
	if (IsRecording())
	{
		StopInternal(TEXT("the world was torn down"));
	}
	Pipe.WaitUntilEmpty();
	Super::Deinitialize();
}

bool UPlayCheckSceneRecorder::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

bool UPlayCheckSceneRecorder::IsRecording() const
{
	return State.IsValid() && State->bRecording;
}

TValueOrError<FPlayCheckSceneRecordingStatus, FString> UPlayCheckSceneRecorder::StartRecording(const FPlayCheckSceneRecordOptions& Options)
{
	UWorld* const World = GetWorld();
	if (World == nullptr)
	{
		return MakeError(FString(TEXT("The recorder has no world.")));
	}
	if (IsRecording())
	{
		return MakeError(FString::Printf(TEXT("Already recording '%s'; stop it first."), *State->Info.Name));
	}
	const auto ValidTolerance = [](const float Tolerance) { return FMath::IsFinite(Tolerance) && Tolerance >= 0.0f; };
	if (Options.EveryNFrames < 1 || Options.KeyframeEveryNSamples < 1 || Options.MaxMemoryMB < 1
		|| !ValidTolerance(Options.PositionTolerance) || !ValidTolerance(Options.RotationTolerance) || !ValidTolerance(Options.VelocityTolerance))
	{
		return MakeError(FString(TEXT("EveryNFrames, KeyframeEveryNSamples and MaxMemoryMB must be 1 or more, and tolerances finite and 0 or more.")));
	}
	TValueOrError<FSubject, FString> Subject = ResolveSubject(*World, Options.Subject, /*bBearingFromView=*/false);
	if (Subject.HasError())
	{
		return MakeError(Subject.StealError());
	}

	// Everything that can fail happens on a new state first; the previous recording is replaced only on success.
	TUniquePtr<FRecorderState> NewState = MakeUnique<FRecorderState>();
	NewState->Options = Options;
	NewState->World = World;
	NewState->Info.FormatVersion = static_cast<int32>(RecordingFormatVersion);
	NewState->Info.Name = Options.Name.IsEmpty() ? UE::PlayCheckScene::SnapshotFileBaseName(*World) : FPaths::MakeValidFileName(Options.Name, TEXT('_'));
	NewState->Info.World = MakeWorldInfo(*World);
	NewState->Info.StartFrame = static_cast<int64>(GFrameCounter);
	NewState->Info.StartWorldTimeMs = FMath::RoundToInt64(World->GetTimeSeconds() * 1000.0);
	NewState->Info.ProcessId = static_cast<int32>(FPlatformProcess::GetCurrentProcessId());
	NewState->Info.ProcessInstance = FApp::GetInstanceId().ToString(EGuidFormats::DigitsWithHyphens);
	NewState->Info.Options = Options;
	// The header keeps the paths as the reader indexes them (trimmed, no repeats): Properties records refer to them by index.
	NewState->PropertyReader.Emplace(Options.Properties);
	if (NewState->PropertyReader->Num() > MaxRecordedProperties)
	{
		return MakeError(FString::Printf(TEXT("A recording can follow at most %d properties, got %d."), MaxRecordedProperties, NewState->PropertyReader->Num()));
	}
	NewState->Info.Options.Properties = NewState->PropertyReader->GetPaths();
	NewState->Options.Properties = NewState->PropertyReader->GetPaths();
	if (!Subject.GetValue().bResolved)
	{
		NewState->SubjectMode = ESubjectMode::None;
	}
	else if (Subject.GetValue().Kind == EPlayCheckSceneSubjectKind::Point)
	{
		NewState->SubjectMode = ESubjectMode::Fixed;
		NewState->FixedLocation = Subject.GetValue().Location;
		NewState->FixedYaw = Subject.GetValue().FacingYaw;
	}
	else if (Subject.GetValue().Kind == EPlayCheckSceneSubjectKind::Actor)
	{
		NewState->SubjectMode = ESubjectMode::Actor;
		NewState->SubjectActor = Subject.GetValue().Actor;
	}
	else
	{
		NewState->SubjectMode = ESubjectMode::Player;
	}
	if (Options.bWriteBinaryFile || Options.bWriteJsonLines)
	{
		TValueOrError<TSharedRef<FBackground>, FString> Background = OpenBackground(Options, NewState->Info);
		if (Background.HasError())
		{
			return MakeError(Background.StealError());
		}
		NewState->Background = Background.GetValue();
	}

	Pipe.WaitUntilEmpty();
	State = MoveTemp(NewState);
	State->Filter.Emplace(Options.Classes, Options.Tags, Options.NamePattern, Options.bIncludeEnvironment);
	State->Current.Reserve(ChunkBytes + 64 * 1024);
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		State->Seen.Add(*It);
		TrackIfWanted(*State, **It);
	}
	State->PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &UPlayCheckSceneRecorder::OnPostActorTick);
	State->SpawnHandle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &UPlayCheckSceneRecorder::OnActorSpawned));
	State->DestroyHandle = World->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateUObject(this, &UPlayCheckSceneRecorder::OnActorDestroyed));
	State->LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UPlayCheckSceneRecorder::OnLevelAddedToWorld);
	State->bRecording = true;
	UE_LOGF(LogPlayCheckScene, Display, "[PlayCheckScene] recording_started name=%ls actors=%d", *State->Info.Name, State->Tracked.Num());
	// After the line above, so a recording does not open with a line about itself.
	if (Options.bCaptureLogs)
	{
		// Under multiplayer PIE each world records the lines logged while it ticked; outside PIE, every line.
		State->LogSubscription = FLogCapture::Get().Subscribe(World->GetOutermost()->GetPIEInstanceID(), ToLogVerbosity(Options.LogVerbosity),
			Options.LogCategories.TrimStartAndEnd());
	}
	return MakeValue(GetStatus());
}

void UPlayCheckSceneRecorder::OnActorSpawned(AActor* const Actor)
{
	// Classified at the next sample, once the actor has finished spawning and registered its components.
	if (IsRecording() && Actor != nullptr)
	{
		State->PendingSpawns.Add(Actor);
	}
}

void UPlayCheckSceneRecorder::OnActorDestroyed(AActor* const Actor)
{
	// An actor destroyed before the sample that would have classified it is classified now, while its components
	// are still registered, so its add and remove both make it into the recording. Tracked actors need nothing here:
	// the next sample finds them gone.
	if (IsRecording() && Actor != nullptr && !State->Seen.Contains(Actor))
	{
		State->Seen.Add(Actor);
		TrackIfWanted(*State, *Actor);
	}
}

void UPlayCheckSceneRecorder::OnLevelAddedToWorld(ULevel* const Level, UWorld* const InWorld)
{
	// Streaming a level in spawns nothing, so its actors join the way spawned ones do: classified at the next sample.
	if (IsRecording() && Level != nullptr && InWorld == State->World.Get())
	{
		for (AActor* const Actor : Level->Actors)
		{
			if (Actor != nullptr)
			{
				State->PendingSpawns.Add(Actor);
			}
		}
	}
}

void UPlayCheckSceneRecorder::OnPostActorTick(UWorld* const TickedWorld, const ELevelTick TickType, const float DeltaSeconds)
{
	if (IsRecording() && TickedWorld == State->World.Get())
	{
		SampleFrame();
	}
}

void UPlayCheckSceneRecorder::SampleFrame()
{
	FRecorderState& S = *State;
	if (S.TicksSeen++ % S.Options.EveryNFrames != 0)
	{
		// Effects are checked on every tick, sampled or not: a one-shot can start and finish between two samples.
		if (S.Options.bRecordEffects)
		{
			if (const UWorld* const World = S.World.Get())
			{
				const AGameStateBase* const GameState = World->GetGameState();
				const double WorldSeconds = World->GetTimeSeconds();
				SampleEffects(*World, GFrameCounter, WorldSeconds, GameState != nullptr ? GameState->GetServerWorldTimeSeconds() : WorldSeconds);
				CheckLimits();
			}
		}
		return;
	}
	const double StartSeconds = FPlatformTime::Seconds();
	UWorld* const World = S.World.Get();

	for (const TWeakObjectPtr<AActor>& Weak : S.PendingSpawns)
	{
		AActor* const Actor = Weak.Get();
		if (Actor != nullptr && !S.Seen.Contains(Actor))
		{
			S.Seen.Add(Actor);
			TrackIfWanted(S, *Actor);
		}
	}
	S.PendingSpawns.Reset();

	const bool bKeyframe = S.Index.Num() % S.Options.KeyframeEveryNSamples == 0;
	S.Scratch.Reset();
	S.PropertyScratch.Reset();
	const int32 PropertyCount = S.PropertyReader.IsSet() ? S.PropertyReader->Num() : 0;
	for (int32 Index = 0; Index < S.Tracked.Num();)
	{
		FTrackedActor& Tracked = S.Tracked[Index];
		const AActor* const Actor = Tracked.Actor.Get();
		if (Actor == nullptr)
		{
			WriteActorRemoved(S.Current, GFrameCounter, Tracked.Id);
			S.Actors.FindChecked(Tracked.Id).RemovedFrame = static_cast<int64>(GFrameCounter);
			++S.ActorsRemoved;
			S.Tracked.RemoveAtSwap(Index, EAllowShrinking::No);
			continue;
		}
		const FRotator Rotation = Actor->GetActorRotation();
		FSampleRecord Sample;
		Sample.Id = Tracked.Id;
		Sample.Location = FVector3f(Actor->GetActorLocation());
		Sample.Rotation = FVector3f(Rotation.Pitch, Rotation.Yaw, Rotation.Roll);
		Sample.Velocity = FVector3f(Actor->GetVelocity());
		if (bKeyframe || !Tracked.bWritten || Moved(Sample, Tracked.Last, S.Options))
		{
			S.Scratch.Add(Sample);
			Tracked.Last = Sample;
			Tracked.bWritten = true;
		}
		if (PropertyCount > 0)
		{
			// A keyframe writes every value the actor has, so a read starting there knows them all; every frame, keyframes
			// included, writes a change, including a value going away, which readers that started earlier must also see.
			Tracked.LastProperties.SetNum(PropertyCount);
			for (int32 Property = 0; Property < PropertyCount; ++Property)
			{
				TOptional<FString> Value = S.PropertyReader->Read(*Actor, Property);
				if ((bKeyframe && Value.IsSet()) || Value != Tracked.LastProperties[Property])
				{
					S.PropertyScratch.Add({ Tracked.Id, static_cast<uint16>(Property), Value });
				}
				Tracked.LastProperties[Property] = MoveTemp(Value);
			}
		}
		++Index;
	}

	FFrameHeader Header;
	Header.Frame = GFrameCounter;
	Header.WorldSeconds = World->GetTimeSeconds();
	const AGameStateBase* const GameState = World->GetGameState();
	Header.ServerWorldSeconds = GameState != nullptr ? GameState->GetServerWorldTimeSeconds() : Header.WorldSeconds;
	Header.bKeyframe = bKeyframe;
	switch (S.SubjectMode)
	{
	case ESubjectMode::Fixed:
		Header.bHasSubject = true;
		Header.SubjectLocation = FVector3f(S.FixedLocation);
		Header.SubjectYaw = static_cast<float>(S.FixedYaw);
		break;
	case ESubjectMode::Player:
	{
		TValueOrError<FSubject, FString> Subject = ResolveSubject(*World, S.Options.Subject, /*bBearingFromView=*/false);
		if (Subject.HasValue() && Subject.GetValue().bResolved)
		{
			Header.bHasSubject = true;
			Header.SubjectLocation = FVector3f(Subject.GetValue().Location);
			Header.SubjectYaw = static_cast<float>(Subject.GetValue().FacingYaw);
		}
		break;
	}
	case ESubjectMode::Actor:
		if (const AActor* const SubjectActor = S.SubjectActor.Get())
		{
			Header.bHasSubject = true;
			Header.SubjectLocation = FVector3f(SubjectActor->GetActorLocation());
			Header.SubjectYaw = static_cast<float>(SubjectActor->GetActorRotation().Yaw);
		}
		break;
	default:
		break;
	}
	// Lines logged since the last sample go first, with this frame's times or, if they were logged in the last
	// sampled frame after it was sampled, with that frame's.
	WriteQueuedLogLines(Header.WorldSeconds, Header.ServerWorldSeconds);
	if (S.Options.bRecordEffects)
	{
		SampleEffects(*World, Header.Frame, Header.WorldSeconds, Header.ServerWorldSeconds);
	}
	// The frame's records start with its property values, so the index points there.
	const int32 FrameRecordsStart = S.Current.Num();
	if (!S.PropertyScratch.IsEmpty())
	{
		WriteProperties(S.Current, Header.Frame, S.PropertyScratch);
	}
	WriteFrame(S.Current, Header, S.Scratch);
	S.Index.Add({ Header.Frame, S.Chunks.Num(), FrameRecordsStart, bKeyframe });
	S.bSampled = true;
	S.LastSampleFrame = Header.Frame;
	S.LastSampleWorldSeconds = Header.WorldSeconds;
	S.LastSampleServerWorldSeconds = Header.ServerWorldSeconds;
	S.SamplesWritten += S.Scratch.Num();
	S.SampleSecondsLast = FPlatformTime::Seconds() - StartSeconds;
	S.SampleSecondsTotal += S.SampleSecondsLast;
	S.SampleSecondsMax = FMath::Max(S.SampleSecondsMax, S.SampleSecondsLast);
	CheckLimits();
}

void UPlayCheckSceneRecorder::CheckLimits()
{
	FRecorderState& S = *State;
	if (S.Current.Num() >= ChunkBytes)
	{
		Seal();
	}
	if (S.SealedBytes + S.Current.Num() + S.EffectBytes > static_cast<int64>(S.Options.MaxMemoryMB) * 1024 * 1024)
	{
		StopInternal(FString::Printf(TEXT("it reached MaxMemoryMB (%d)"), S.Options.MaxMemoryMB));
	}
}

void UPlayCheckSceneRecorder::SampleEffects(const UWorld& World, const uint64 Frame, const double WorldSeconds, const double ServerWorldSeconds)
{
	FRecorderState& S = *State;
	const auto End = [&S, Frame](const FRecorderState::FPlayingEffect& Playing)
	{
		FPlayCheckSceneRecordedEffect& Ended = S.Effects[Playing.Index];
		Ended.EndFrame = static_cast<int64>(Frame);
		WriteEffectEnded(S.Current, Frame, static_cast<uint32>(Ended.Id));
	};
	S.EffectScratch.Reset();
	ForEachPlayingEffect(World, [&](const UFXSystemComponent& Effect)
	{
		const FObjectKey Key(&Effect);
		const FObjectKey Asset(Effect.GetFXSystemAsset());
		S.EffectScratch.Add(Key);
		if (const FRecorderState::FPlayingEffect* const Playing = S.PlayingEffects.Find(Key))
		{
			if (Playing->Asset == Asset)
			{
				return;
			}
			// Given another asset while playing, which restarts it: that play ends and a new one starts.
			End(*Playing);
			S.PlayingEffects.Remove(Key);
		}
		FPlayCheckSceneRecordedEffect& Started = S.Effects.AddDefaulted_GetRef();
		Started.Id = S.Effects.Num();
		Started.AssetName = EffectAssetName(Effect);
		Started.Asset = EffectAssetPath(Effect);
		if (const AActor* const Owner = EffectOwner(Effect))
		{
			Started.Owner = Owner->GetActorNameOrLabel();
		}
		// Rounded before it is written, so the file reads back the same whole centimetres.
		Started.Location = Whole(Effect.GetComponentLocation());
		Started.StartFrame = static_cast<int64>(Frame);
		Started.StartWorldTimeMs = FMath::RoundToInt64(WorldSeconds * 1000.0);
		Started.StartServerWorldTimeMs = FMath::RoundToInt64(ServerWorldSeconds * 1000.0);
		S.PlayingEffects.Add(Key, { S.Effects.Num() - 1, Asset });
		S.EffectBytes += sizeof(FPlayCheckSceneRecordedEffect)
			+ (Started.AssetName.Len() + Started.Asset.Len() + Started.Owner.Get(FString()).Len() + 3) * static_cast<int64>(sizeof(TCHAR));

		FEffectStartedRecord Record;
		Record.Frame = Frame;
		Record.WorldSeconds = WorldSeconds;
		Record.ServerWorldSeconds = ServerWorldSeconds;
		Record.Id = static_cast<uint32>(Started.Id);
		Record.AssetName = Started.AssetName;
		Record.Asset = Started.Asset;
		Record.Owner = Started.Owner;
		Record.Location = Started.Location;
		WriteEffectStarted(S.Current, Record);
	});
	// Stopped, returned to its pool or destroyed since the last check.
	for (auto It = S.PlayingEffects.CreateIterator(); It; ++It)
	{
		if (!S.EffectScratch.Contains(It.Key()))
		{
			End(It.Value());
			It.RemoveCurrent();
		}
	}
}

void UPlayCheckSceneRecorder::Seal()
{
	FRecorderState& S = *State;
	if (S.Current.IsEmpty())
	{
		return;
	}
	TSharedRef<TArray<uint8>> Sealed = MakeShared<TArray<uint8>>(MoveTemp(S.Current));
	S.Current = TArray<uint8>();
	S.Current.Reserve(ChunkBytes + 64 * 1024);
	S.SealedBytes += Sealed->Num();
	S.Chunks.Add(Sealed);
	if (S.Background.IsValid())
	{
		Pipe.Launch(TEXT("PlayCheckSceneRecorder.Write"), [Background = S.Background, Chunk = TSharedRef<const TArray<uint8>>(Sealed)]()
		{
			Background->Write(*Chunk);
		});
	}
}

void UPlayCheckSceneRecorder::StopInternal(const FString& Reason)
{
	FRecorderState& S = *State;
	FWorldDelegates::OnWorldPostActorTick.Remove(S.PostTickHandle);
	FWorldDelegates::LevelAddedToWorld.Remove(S.LevelAddedHandle);
	if (UWorld* const World = S.World.Get())
	{
		World->RemoveOnActorSpawnedHandler(S.SpawnHandle);
		World->RemoveOnActorDestroyedHandler(S.DestroyHandle);
	}
	if (S.LogSubscription.IsValid())
	{
		// Lines logged since the last sample take the current times, or the last sample's when the world is gone.
		const UWorld* const World = S.World.Get();
		const AGameStateBase* const GameState = World != nullptr ? World->GetGameState() : nullptr;
		const double WorldSeconds = World != nullptr ? World->GetTimeSeconds() : S.LastSampleWorldSeconds;
		// Unsubscribe first: a line logged on another thread between the last drain and unsubscribing would be lost.
		FLogCapture::Get().Unsubscribe(S.LogSubscription);
		WriteQueuedLogLines(WorldSeconds, GameState != nullptr ? GameState->GetServerWorldTimeSeconds() : WorldSeconds);
		S.LogSubscription.Reset();
	}
	Seal();
	S.bRecording = false;
	S.StopReason = Reason;
	if (S.Background.IsValid())
	{
		Pipe.Launch(TEXT("PlayCheckSceneRecorder.Close"), [Background = S.Background]() { Background->Close(); });
		Pipe.WaitUntilEmpty();
		// The recording in memory is whole either way, but a file that failed must not read as finished.
		const FString WriteError = S.Background->GetError();
		if (!WriteError.IsEmpty())
		{
			S.StopReason += TEXT(", but ") + WriteError;
			UE_LOGF(LogPlayCheckScene, Error, "[PlayCheckScene] recording_write_failed name=%ls %ls", *S.Info.Name, *WriteError);
		}
		if (!S.Background->BinaryPath.IsEmpty())
		{
			UE_LOGF(LogPlayCheckScene, Display, "[PlayCheckScene] recording_file=%ls", *S.Background->BinaryPath);
		}
		if (!S.Background->JsonLinesPath.IsEmpty())
		{
			UE_LOGF(LogPlayCheckScene, Display, "[PlayCheckScene] recording_jsonl=%ls", *S.Background->JsonLinesPath);
		}
	}
	UE_LOGF(LogPlayCheckScene, Display, "[PlayCheckScene] recording_stopped name=%ls frames=%d because %ls", *S.Info.Name, S.Index.Num(), *Reason);
}

TValueOrError<FPlayCheckSceneRecordingStatus, FString> UPlayCheckSceneRecorder::StopRecording()
{
	if (!IsRecording())
	{
		return MakeError(FString(TEXT("Not recording.")));
	}
	StopInternal(TEXT("it was asked to stop"));
	return MakeValue(GetStatus());
}

void UPlayCheckSceneRecorder::FlushBackground()
{
	Pipe.WaitUntilEmpty();
}

FPlayCheckSceneRecordingStatus UPlayCheckSceneRecorder::GetStatus() const
{
	FPlayCheckSceneRecordingStatus Status;
	Status.bRecording = IsRecording();
	if (!State.IsValid())
	{
		return Status;
	}
	const FRecorderState& S = *State;
	Status.Name = S.Info.Name;
	Status.StoppedBecause = S.bRecording ? FString() : S.StopReason;
	Status.StartFrame = S.Index.IsEmpty() ? S.Info.StartFrame : static_cast<int64>(S.Index[0].Frame);
	Status.LastFrame = S.Index.IsEmpty() ? 0 : static_cast<int64>(S.Index.Last().Frame);
	Status.Frames = S.Index.Num();
	Status.ActorsTracked = S.Tracked.Num();
	Status.ActorsAdded = S.Actors.Num();
	Status.ActorsRemoved = S.ActorsRemoved;
	Status.SamplesWritten = S.SamplesWritten;
	Status.Bytes = S.SealedBytes + S.Current.Num() + S.EffectBytes;
	Status.BytesPerFrame = S.Index.IsEmpty() ? 0 : static_cast<int32>(Status.Bytes / S.Index.Num());
	Status.SampleUsAverage = S.Index.IsEmpty() ? 0 : FMath::RoundToInt32(S.SampleSecondsTotal * 1.0e6 / S.Index.Num());
	Status.SampleUsMax = FMath::RoundToInt32(S.SampleSecondsMax * 1.0e6);
	Status.SampleUsLast = FMath::RoundToInt32(S.SampleSecondsLast * 1.0e6);
	Status.LogLines = S.LogIndex.Num();
	Status.LogLinesDropped = S.LogLinesDropped;
	Status.EffectsStarted = S.Effects.Num();
	if (S.PropertyReader.IsSet() && S.PropertyReader->Num() > 0 && !S.Index.IsEmpty())
	{
		// Always set once there is something to judge by, so a reader can tell "all found" from "not asked".
		Status.PropertiesNotFound = S.PropertyReader->NotFound();
	}
	if (S.Background.IsValid())
	{
		FPlayCheckSceneRecordingFiles& Files = Status.Files.Emplace();
		Files.BinaryPath = S.Background->BinaryPath;
		Files.BinaryBytes = S.Background->BinaryBytes.load();
		Files.JsonLinesPath = S.Background->JsonLinesPath;
		Files.JsonLinesBytes = S.Background->JsonLinesBytes.load();
		Files.BackgroundConvertUs = S.Background->ConvertMicroseconds.load();
		Files.bBackgroundBusy = Pipe.HasWork();
		Files.WriteError = S.Background->GetError();
	}
	return Status;
}

TValueOrError<FPlayCheckSceneFrames, FString> UPlayCheckSceneRecorder::GetFrames(const TOptional<int64> FromFrame, const TOptional<int64> ToFrame, const int32 Every,
	const FString& NamePattern, const int32 MaxFrames) const
{
	if (!State.IsValid())
	{
		return MakeError(FString(TEXT("Nothing has been recorded in this world; start a recording first.")));
	}
	TArray<TConstArrayView<uint8>> Chunks;
	for (const TSharedRef<const TArray<uint8>>& Chunk : State->Chunks)
	{
		Chunks.Add(*Chunk);
	}
	Chunks.Add(State->Current);
	return ReadFrames(State->Info, Chunks, State->Index, State->Actors, FromFrame, ToFrame, Every, NamePattern, MaxFrames);
}

TValueOrError<FPlayCheckSceneRecordedEffects, FString> UPlayCheckSceneRecorder::GetEffects(const TOptional<int64> FromFrame, const TOptional<int64> ToFrame,
	const FString& AssetPattern, const int32 MaxEffects) const
{
	if (!State.IsValid())
	{
		return MakeError(FString(TEXT("Nothing has been recorded in this world; start a recording first.")));
	}
	if (!State->Options.bRecordEffects)
	{
		return MakeError(FString(TEXT("This recording was started with RecordEffects off.")));
	}
	return SelectEffects(State->Info, State->Effects, FromFrame, ToFrame, AssetPattern, MaxEffects);
}

void UPlayCheckSceneRecorder::WriteQueuedLogLines(const double CurrentWorldSeconds, const double CurrentServerWorldSeconds)
{
	FRecorderState& S = *State;
	if (!S.LogSubscription.IsValid())
	{
		return;
	}
	int64 QueueDropped = 0;
	const TArray<FCapturedLogLineRef> Lines = S.LogSubscription->Drain(QueueDropped);
	// Checked per line, so a burst of long lines stops at MaxMemoryMB rather than far past it; the sample's own check
	// then stops the recording.
	const int64 MemoryLimit = static_cast<int64>(S.Options.MaxMemoryMB) * 1024 * 1024;
	int64 OverMemory = 0;
	for (const FCapturedLogLineRef& Line : Lines)
	{
		if (S.SealedBytes + S.Current.Num() + S.EffectBytes > MemoryLimit)
		{
			OverMemory = Lines.Num() - (&Line - Lines.GetData());
			break;
		}
		const bool bInLastSample = S.bSampled && Line->Frame <= S.LastSampleFrame;
		FString* Category = S.CategoryNames.Find(Line->Category);
		if (Category == nullptr)
		{
			Category = &S.CategoryNames.Add(Line->Category, Line->Category.ToString());
		}
		FLogLineRecord Record;
		Record.Frame = Line->Frame;
		Record.WorldSeconds = bInLastSample ? S.LastSampleWorldSeconds : CurrentWorldSeconds;
		Record.ServerWorldSeconds = bInLastSample ? S.LastSampleServerWorldSeconds : CurrentServerWorldSeconds;
		Record.Verbosity = Line->Verbosity;
		Record.Kind = Line->Kind == ECapturedLogKind::BlueprintException ? EPlayCheckSceneLogKind::BlueprintException : EPlayCheckSceneLogKind::Line;
		Record.bGameThread = Line->bGameThread;
		Record.bTruncated = Line->bTruncated;
		Record.PIEInstance = Line->PIEInstance;
		Record.Category = Category;
		Record.Message = &Line->Message;
		Record.Site = &Line->Site;
		Record.ExceptionType = &Line->ExceptionType;
		Record.CallStack = &Line->CallStack;
		S.LogIndex.Add({ S.Chunks.Num(), WriteLogLine(S.Current, Record) });
	}
	const int64 Dropped = QueueDropped + OverMemory;
	if (Dropped > 0)
	{
		// After the lines that were kept, which are the earliest: the file says where the rest were lost.
		S.LogLinesDropped += Dropped;
		static const FString Category(TEXT("LogPlayCheckScene"));
		const FString Message = OverMemory > 0
			? FString::Printf(TEXT("%lld log lines dropped: the recording reached MaxMemoryMB (%d)"), Dropped, S.Options.MaxMemoryMB)
			: FString::Printf(TEXT("%lld log lines dropped: more than %d arrived between two samples"), Dropped, FLogSubscription::MaxQueuedLines);
		FLogLineRecord Marker;
		Marker.Frame = Lines.IsEmpty() ? (S.bSampled ? S.LastSampleFrame + 1 : static_cast<uint64>(S.Info.StartFrame)) : Lines.Last()->Frame;
		Marker.WorldSeconds = CurrentWorldSeconds;
		Marker.ServerWorldSeconds = CurrentServerWorldSeconds;
		Marker.Verbosity = ELogVerbosity::Warning;
		Marker.Kind = EPlayCheckSceneLogKind::LinesDropped;
		Marker.Category = &Category;
		Marker.Message = &Message;
		Marker.LinesDropped = Dropped;
		S.LogIndex.Add({ S.Chunks.Num(), WriteLogLine(S.Current, Marker) });
	}
}

TValueOrError<FPlayCheckSceneLogs, FString> UPlayCheckSceneRecorder::GetLogs(const TOptional<int64> FromFrame, const TOptional<int64> ToFrame,
	const FString& CategoryPattern, const FString& TextPattern, const EPlayCheckSceneLogVerbosity Verbosity, const int32 MaxLines) const
{
	if (!State.IsValid())
	{
		return MakeError(FString(TEXT("Nothing has been recorded in this world; start a recording first.")));
	}
	TValueOrError<FLogLineFilter, FString> Filter = FLogLineFilter::Make(FromFrame, ToFrame, CategoryPattern, TextPattern, Verbosity, MaxLines);
	if (Filter.HasError())
	{
		return MakeError(Filter.StealError());
	}
	// Decoded from the chunks as they are filtered: nothing is stored twice and only the kept lines are copied out.
	for (const FLogRecordRef& Ref : State->LogIndex)
	{
		const TConstArrayView<uint8> Chunk = Ref.Chunk < State->Chunks.Num() ? TConstArrayView<uint8>(*State->Chunks[Ref.Chunk]) : TConstArrayView<uint8>(State->Current);
		TValueOrError<FPlayCheckSceneLogEntry, FString> Line = ReadLogLine(Chunk, Ref.Offset);
		if (Line.HasError())
		{
			return MakeError(Line.StealError());
		}
		Filter.GetValue().Offer(Line.StealValue());
	}
	FPlayCheckSceneLogs Result;
	Result.Recording = State->Info;
	Result.Stats = Filter.GetValue().Finish(Result.Lines);
	return MakeValue(MoveTemp(Result));
}

namespace UE::PlayCheckScene::Private
{
namespace
{
	// Hands every log line in a .pcsrec file to OnLine with the file's header, oldest first, and returns the header.
	TValueOrError<FPlayCheckSceneRecordingInfo, FString> ReadLogLines(const FString& Path, TFunction<void(const FPlayCheckSceneRecordingInfo&, FPlayCheckSceneLogEntry&&)> OnLine)
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path))
		{
			return MakeError(FString::Printf(TEXT("Could not read '%s'."), *Path));
		}
		FMemoryReader Ar(Bytes, /*bIsPersistent=*/true);
		TValueOrError<FPlayCheckSceneRecordingInfo, FString> Info = ReadFileHeader(Ar);
		if (Info.HasError())
		{
			return MakeError(FString::Printf(TEXT("%s: %s"), *Path, *Info.GetError()));
		}
		FRecordingReader Reader;
		Reader.OnLogLine = [&OnLine, &Info](const FPlayCheckSceneLogEntry& Line) { OnLine(Info.GetValue(), FPlayCheckSceneLogEntry(Line)); };
		TValueOrError<void, FString> Fed = Reader.Feed(TConstArrayView<uint8>(Bytes.GetData() + Ar.Tell(), Bytes.Num() - Ar.Tell()));
		if (Fed.HasError())
		{
			return MakeError(FString::Printf(TEXT("%s: %s"), *Path, *Fed.GetError()));
		}
		return Info;
	}
}
}

TValueOrError<FPlayCheckSceneLogs, FString> UE::PlayCheckScene::LoadRecordingLogs(const FString& Path, const TOptional<int64> FromFrame, const TOptional<int64> ToFrame,
	const FString& CategoryPattern, const FString& TextPattern, const EPlayCheckSceneLogVerbosity Verbosity, const int32 MaxLines)
{
	TValueOrError<FLogLineFilter, FString> Filter = FLogLineFilter::Make(FromFrame, ToFrame, CategoryPattern, TextPattern, Verbosity, MaxLines);
	if (Filter.HasError())
	{
		return MakeError(Filter.StealError());
	}
	TValueOrError<FPlayCheckSceneRecordingInfo, FString> Info = ReadLogLines(Path, [&Filter](const FPlayCheckSceneRecordingInfo&, FPlayCheckSceneLogEntry&& Line) { Filter.GetValue().Offer(MoveTemp(Line)); });
	if (Info.HasError())
	{
		return MakeError(Info.StealError());
	}
	FPlayCheckSceneLogs Result;
	Result.Recording = Info.StealValue();
	Result.Stats = Filter.GetValue().Finish(Result.Lines);
	return MakeValue(MoveTemp(Result));
}

TValueOrError<FPlayCheckSceneTimeline, FString> UE::PlayCheckScene::MergeRecordingLogs(const TArray<FString>& Paths, const TOptional<int64> FromServerTimeMs,
	const TOptional<int64> ToServerTimeMs, const FString& CategoryPattern, const FString& TextPattern, const EPlayCheckSceneLogVerbosity Verbosity, const int32 MaxLines)
{
	if (Paths.IsEmpty())
	{
		return MakeError(FString(TEXT("Name at least one recording file.")));
	}
	TValueOrError<FLogLineFilter, FString> Filter = FLogLineFilter::Make({}, {}, CategoryPattern, TextPattern, Verbosity, MaxLines);
	if (Filter.HasError())
	{
		return MakeError(Filter.StealError());
	}
	FPlayCheckSceneTimeline Timeline;
	int32 LinesInRecordings = 0;
	int32 DuplicatesMerged = 0;
	// A line from outside any world reaches every world's recording in its process, so each is kept as many times as
	// the recording with the most copies has it: a line logged twice in a frame stays two lines.
	TMap<FString, int32> SharedLinesKept;
	int32 Matched = 0;
	for (const FString& Path : Paths)
	{
		const int32 Source = Timeline.Sources.Num();
		TMap<FString, int32> SharedLinesInSource;
		TValueOrError<FPlayCheckSceneRecordingInfo, FString> Info = ReadLogLines(Path, [&](const FPlayCheckSceneRecordingInfo& Recording, FPlayCheckSceneLogEntry&& Line)
		{
			++LinesInRecordings;
			// Filtered first, so only the lines that can be returned are sorted.
			if ((FromServerTimeMs.IsSet() && Line.ServerWorldTimeMs < FromServerTimeMs.GetValue())
				|| (ToServerTimeMs.IsSet() && Line.ServerWorldTimeMs > ToServerTimeMs.GetValue()) || !Filter.GetValue().Matches(Line))
			{
				return;
			}
			// The process instance, a GUID, not its id, which another machine or a later run can reuse.
			if (!Line.PIEInstance.IsSet() && Line.Kind == EPlayCheckSceneLogKind::Line && !Recording.ProcessInstance.IsEmpty())
			{
				const FString Key = FString::Printf(TEXT("%s|%lld|%d|%d|%s|%s"), *Recording.ProcessInstance, Line.Frame, static_cast<int32>(Line.Verbosity), Line.bGameThread ? 1 : 0, *Line.Category, *Line.Message);
				const int32 Copy = ++SharedLinesInSource.FindOrAdd(Key);
				int32& Kept = SharedLinesKept.FindOrAdd(Key);
				if (Copy <= Kept)
				{
					++DuplicatesMerged;
					return;
				}
				Kept = Copy;
			}
			++Matched;
			Line.Source = Source;
			Timeline.Lines.Add(MoveTemp(Line));
			// Bounded as it reads, by server time, so a small MaxLines never holds a whole run's lines.
			if (Timeline.Lines.Num() >= 2 * MaxLines)
			{
				Algo::StableSortBy(Timeline.Lines, &FPlayCheckSceneLogEntry::ServerWorldTimeMs);
				Timeline.Lines.RemoveAt(0, Timeline.Lines.Num() - MaxLines, EAllowShrinking::No);
			}
		});
		if (Info.HasError())
		{
			return MakeError(Info.StealError());
		}
		Timeline.Sources.Add({ Path, Info.StealValue() });
	}
	// Server world time is the clock every process shares; within one recording, recorded order breaks ties.
	Algo::StableSortBy(Timeline.Lines, &FPlayCheckSceneLogEntry::ServerWorldTimeMs);
	if (Timeline.Lines.Num() > MaxLines)
	{
		Timeline.Lines.RemoveAt(0, Timeline.Lines.Num() - MaxLines);
	}
	Timeline.Stats.LinesInRecording = LinesInRecordings;
	Timeline.Stats.LinesMatched = Matched;
	Timeline.Stats.LinesReturned = Timeline.Lines.Num();
	Timeline.Stats.bTruncated = Matched > Timeline.Lines.Num();
	Timeline.Stats.DuplicatesMerged = DuplicatesMerged;
	return MakeValue(MoveTemp(Timeline));
}

TValueOrError<FPlayCheckSceneFrames, FString> UE::PlayCheckScene::LoadRecordingFrames(const FString& Path, const TOptional<int64> FromFrame, const TOptional<int64> ToFrame,
	const int32 Every, const FString& NamePattern, const int32 MaxFrames)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		return MakeError(FString::Printf(TEXT("Could not read '%s'."), *Path));
	}
	FMemoryReader Ar(Bytes, /*bIsPersistent=*/true);
	TValueOrError<FPlayCheckSceneRecordingInfo, FString> Info = ReadFileHeader(Ar);
	if (Info.HasError())
	{
		return MakeError(Info.StealError());
	}
	const TConstArrayView<uint8> Records(Bytes.GetData() + Ar.Tell(), Bytes.Num() - Ar.Tell());
	TArray<FFrameIndexEntry> Index;
	TMap<uint32, FPlayCheckSceneRecordedActor> Actors;
	TValueOrError<void, FString> Indexed = IndexRecords(Records, 0, Index, Actors);
	if (Indexed.HasError())
	{
		return MakeError(Indexed.StealError());
	}
	return ReadFrames(Info.GetValue(), MakeArrayView(&Records, 1), Index, Actors, FromFrame, ToFrame, Every, NamePattern, MaxFrames);
}

TValueOrError<FPlayCheckSceneRecordedEffects, FString> UE::PlayCheckScene::LoadRecordingEffects(const FString& Path, const TOptional<int64> FromFrame, const TOptional<int64> ToFrame,
	const FString& AssetPattern, const int32 MaxEffects)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		return MakeError(FString::Printf(TEXT("Could not read '%s'."), *Path));
	}
	FMemoryReader Ar(Bytes, /*bIsPersistent=*/true);
	TValueOrError<FPlayCheckSceneRecordingInfo, FString> Info = ReadFileHeader(Ar);
	if (Info.HasError())
	{
		return MakeError(FString::Printf(TEXT("%s: %s"), *Path, *Info.GetError()));
	}
	FRecordingReader Reader;
	TValueOrError<void, FString> Fed = Reader.Feed(TConstArrayView<uint8>(Bytes.GetData() + Ar.Tell(), Bytes.Num() - Ar.Tell()));
	if (Fed.HasError())
	{
		return MakeError(FString::Printf(TEXT("%s: %s"), *Path, *Fed.GetError()));
	}
	// Ids are handed out in the order effects start, so sorting by id puts them oldest first.
	TArray<FPlayCheckSceneRecordedEffect> Effects;
	Reader.GetEffects().GenerateValueArray(Effects);
	Effects.Sort([](const FPlayCheckSceneRecordedEffect& A, const FPlayCheckSceneRecordedEffect& B) { return A.Id < B.Id; });
	return SelectEffects(Info.GetValue(), Effects, FromFrame, ToFrame, AssetPattern, MaxEffects);
}
