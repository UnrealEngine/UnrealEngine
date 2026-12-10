// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "PlayCheckSceneTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tasks/Pipe.h"
#include "Templates/ValueOrError.h"

#include "PlayCheckSceneRecorder.generated.h"

class AActor;
class ULevel;
namespace UE::PlayCheckScene::Private { struct FRecorderState; struct FFrameHeader; }

/**
 * Records a play world's tracked actors every frame, like video but data: after every world tick, each tracked
 * actor's id, location, rotation and velocity is copied into a binary buffer on the game thread (about 0.1
 * microseconds an actor), with the frame number, world and server time, and the subject's pose. Between keyframes
 * only actors that moved are written. Sealed chunks go to a background task that writes the .pcsrec file and, if
 * asked, JSON Lines. Any frame range can be read back on demand, during or after recording, starting from the
 * keyframe before it. With CaptureLogs, log lines at LogVerbosity are also recorded, stamped with the frame they were logged in.
 *
 * Separate from ObjectTrace and RewindDebuggerToolset on purpose: those read editor trace sessions through
 * TraceServices, which cooked clients and servers do not have, and ObjectTrace records no velocity.
 */
UCLASS(MinimalAPI)
class UPlayCheckSceneRecorder : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UPlayCheckSceneRecorder();
	virtual ~UPlayCheckSceneRecorder() override;

	//~ Begin USubsystem interface
	virtual void Deinitialize() override;
	//~ End USubsystem interface

	/** Play worlds only: an editor-preview or inactive world never ticks a game to record. */
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/**
	 * Starts recording; the first frame is sampled at the end of the next world tick. Fails without touching the
	 * previous recording, which stays readable until a new one starts.
	 */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneRecordingStatus, FString> StartRecording(const FPlayCheckSceneRecordOptions& Options);

	/** Stops recording, finishes the background writes and closes the files. Fails when not recording. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneRecordingStatus, FString> StopRecording();

	PLAYCHECKSCENE_API bool IsRecording() const;

	PLAYCHECKSCENE_API FPlayCheckSceneRecordingStatus GetStatus() const;

	/**
	 * The current or last recording's frames: the actor table and, per frame, every live actor's location,
	 * rotation, velocity, and distance, bearing and direction from the subject.
	 * @param FromFrame First engine frame to include; unset for the start.
	 * @param ToFrame Last engine frame to include; unset for the latest.
	 * @param Every Keep every Nth matching frame.
	 * @param NamePattern Only actors whose name matches (case-insensitive substring, or /regex/); empty for all.
	 * @param MaxFrames Most frames to return; when more match, the latest are kept. 1..1000.
	 */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneFrames, FString> GetFrames(TOptional<int64> FromFrame, TOptional<int64> ToFrame, int32 Every,
		const FString& NamePattern, int32 MaxFrames) const;

	/**
	 * The current or last recording's log lines, oldest first.
	 * @param FromFrame First engine frame to include; unset for the start.
	 * @param ToFrame Last engine frame to include; unset for the latest.
	 * @param CategoryPattern Only lines whose category matches (case-insensitive substring, or /regex/); empty for all.
	 * @param TextPattern Only lines whose message matches, likewise; empty for all.
	 * @param Verbosity The most verbose lines to include: Warning keeps errors and warnings.
	 * @param MaxLines Most lines to return; when more match, the latest are kept. 1..5000.
	 */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneLogs, FString> GetLogs(TOptional<int64> FromFrame, TOptional<int64> ToFrame,
		const FString& CategoryPattern, const FString& TextPattern, EPlayCheckSceneLogVerbosity Verbosity, int32 MaxLines) const;

	/**
	 * The effects the current or last recording saw start (with RecordEffects), oldest first, with a count per asset.
	 * @param FromFrame First engine frame an effect may start on; unset for the start.
	 * @param ToFrame Last engine frame an effect may start on; unset for the latest.
	 * @param AssetPattern Only effects whose asset name matches (case-insensitive substring, or /regex/); empty for all.
	 * @param MaxEffects Most effects to list; when more match, the earliest are kept and counts still cover all. 1..5000.
	 */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneRecordedEffects, FString> GetEffects(TOptional<int64> FromFrame, TOptional<int64> ToFrame,
		const FString& AssetPattern, int32 MaxEffects) const;

	/** Blocks until the background task has written everything sealed so far. */
	PLAYCHECKSCENE_API void FlushBackground();

private:
	void OnPostActorTick(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);
	void OnActorSpawned(AActor* Actor);
	void OnActorDestroyed(AActor* Actor);
	void OnLevelAddedToWorld(ULevel* Level, UWorld* InWorld);
	void SampleFrame();
	// Seals the chunk when it is full and stops at MaxMemoryMB; after every write, sampled tick or not.
	void CheckLimits();
	// Writes an EffectStarted record for each effect playing that was not at the last check, and EffectEnded for each gone.
	void SampleEffects(const UWorld& World, uint64 Frame, double WorldSeconds, double ServerWorldSeconds);
	void Seal();
	void StopInternal(const FString& Reason);
	// Writes the log lines queued since the last sample, with the times of the frames they were logged in.
	void WriteQueuedLogLines(double CurrentWorldSeconds, double CurrentServerWorldSeconds);

	TUniquePtr<UE::PlayCheckScene::Private::FRecorderState> State;
	UE::Tasks::FPipe Pipe{ TEXT("PlayCheckSceneRecorder") };
};

namespace UE::PlayCheckScene
{
	/** Reads a .pcsrec file's frames, with the same parameters as UPlayCheckSceneRecorder::GetFrames. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneFrames, FString> LoadRecordingFrames(const FString& Path, TOptional<int64> FromFrame, TOptional<int64> ToFrame,
		int32 Every, const FString& NamePattern, int32 MaxFrames);

	/** Reads a .pcsrec file's effects, with the same parameters as UPlayCheckSceneRecorder::GetEffects. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneRecordedEffects, FString> LoadRecordingEffects(const FString& Path, TOptional<int64> FromFrame, TOptional<int64> ToFrame,
		const FString& AssetPattern, int32 MaxEffects);

	/** Reads a .pcsrec file's log lines, with the same parameters as UPlayCheckSceneRecorder::GetLogs. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneLogs, FString> LoadRecordingLogs(const FString& Path, TOptional<int64> FromFrame, TOptional<int64> ToFrame,
		const FString& CategoryPattern, const FString& TextPattern, EPlayCheckSceneLogVerbosity Verbosity, int32 MaxLines);

	/**
	 * Merges several .pcsrec files' log lines (a dedicated server's and its clients', or each world of a multiplayer PIE
	 * session) into one list ordered by server world time, each line naming the file it came from.
	 * @param FromServerTimeMs First server world time to include, in milliseconds; unset for the start.
	 * @param ToServerTimeMs Last server world time to include; unset for the end.
	 */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneTimeline, FString> MergeRecordingLogs(const TArray<FString>& Paths, TOptional<int64> FromServerTimeMs,
		TOptional<int64> ToServerTimeMs, const FString& CategoryPattern, const FString& TextPattern, EPlayCheckSceneLogVerbosity Verbosity, int32 MaxLines);
}
