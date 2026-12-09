// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include "InputReplayTypes.h"

class FInputReplayPlayer;
class FInputReplayRecorder;
class FInputReplayRecordingMessageHandler;
class SWidget;

/** Options for a deferred/bounded start; zero means immediate/unbounded. */
struct FInputReplayStartOptions
{
	/** Seconds to wait before the recording/playback actually begins (a countdown overlay shows in the game viewport). */
	float DelaySeconds = 0.0f;

	/**
	 * When set, the delay does not start counting until the first local player controls a pawn whose class name contains
	 * this text, so an unattended run can start once gameplay is up however long matchmaking and loading take.
	 */
	FString WaitForPawnClass;

	/** Recording only: automatically stop after this many seconds. */
	float DurationSeconds = 0.0f;

	/**
	 * Recording only: instead of writing a file on this machine, stream the
	 * recorded events to the requester (via the OnRecordingStream* delegates)
	 * which writes the file itself. For targets whose disk is not writable.
	 */
	bool bStreamToRequester = false;
};

/**
 * Process-wide facade over input recording and playback. Everything runs on
 * the game thread; console commands (Input.Replay.*), the PlayerInputDebugger
 * message endpoint, and tests all drive this same API.
 *
 * Recording and playback may run simultaneously - playing a file while
 * recording produces a recording of the injected events (the echo test).
 */
class FInputReplayService
{
public:
	/** Creates the service on first use. Only call when IsAvailable(). */
	static PLAYERINPUTDEBUGGERREPLAY_API FInputReplayService& Get();

	/** The existing service, or nullptr if it was never created or has been torn down. Never creates it - safe from teardown paths that must not resurrect the singleton. */
	static PLAYERINPUTDEBUGGERREPLAY_API FInputReplayService* TryGet();

	/** False in processes with no platform input to record (commandlets, dedicated servers, headless). */
	static PLAYERINPUTDEBUGGERREPLAY_API bool IsAvailable();

	/**
	 * Destroys the service, stopping any active recording/playback, and latches
	 * so it cannot be resurrected. Called from FCoreDelegates::OnPreExit (the
	 * direct-mode wrapper holds a strong ref to the Slate handler it wraps and
	 * must release it before FSlateApplication::Shutdown) and again, as a
	 * no-op, from module shutdown.
	 */
	static void TearDown();

	/**
	 * Starts recording to OptionalFileName (bare names resolve into the default
	 * recording directory; empty generates a timestamped name). On success
	 * OutMessage is the resolved path, otherwise the failure reason. A non-zero
	 * DelaySeconds defers the actual start (state becomes PendingRecord with a
	 * countdown); a non-zero DurationSeconds auto-stops the recording.
	 */
	PLAYERINPUTDEBUGGERREPLAY_API bool StartRecording(const FString& OptionalFileName, FString& OutMessage, const FInputReplayStartOptions& Options = FInputReplayStartOptions());

	/** Stops the active recording; also cancels a pending (delayed) one. */
	PLAYERINPUTDEBUGGERREPLAY_API bool StopRecording(FString& OutMessage);

	/**
	 * Starts playback of FileName (bare names resolve into the default recording
	 * directory). Playback tuning comes from the Input.Replay.* CVars; a non-zero
	 * Options.DelaySeconds defers the start (state becomes PendingPlayback).
	 */
	PLAYERINPUTDEBUGGERREPLAY_API bool StartPlayback(const FString& FileName, FString& OutMessage, const FInputReplayStartOptions& Options = FInputReplayStartOptions());

	/** Stops the active playback; also cancels a pending (delayed) one. */
	PLAYERINPUTDEBUGGERREPLAY_API bool StopPlayback(FString& OutMessage);

	/**
	 * Plays back a recording held only in memory (uploaded bytes), without
	 * writing it to this machine's disk. The message endpoint uses this so a
	 * tool can replay a local file on a target whose disk is not writable.
	 */
	bool StartPlaybackFromMemory(const TArray<uint8>& Bytes, FString& OutMessage, const FInputReplayStartOptions& Options = FInputReplayStartOptions());

	PLAYERINPUTDEBUGGERREPLAY_API FInputReplayStatus GetStatus() const;

	/**
	 * The Input.Replay.Directory override when set, otherwise
	 * ProjectPersistentDownloadDir/InputRecordings. That fallback resolves under
	 * Saved on desktop/editor but elsewhere on console, so this is not
	 * necessarily under Saved - it is the engine's writable-at-runtime location.
	 */
	static PLAYERINPUTDEBUGGERREPLAY_API FString GetDefaultRecordingDirectory();

	/** The "Uploaded" subfolder of GetDefaultRecordingDirectory - where files uploaded from a tool are cached. */
	static FString GetUploadCacheDirectory();

	/**
	 * Auto-generated recording file name for this process:
	 * InputReplay_<Project>_<Platform>_<TargetType>_<timestamp>.jsonl. Built on
	 * the target so it names the instance the recording came from (the tool
	 * writing a streamed file reuses this name).
	 */
	static FString MakeAutoRecordingFileName();

	/**
	 * Writes uploaded recording bytes into the upload cache under BaseName's
	 * file name (path components stripped) and returns the resolved absolute
	 * path. This caches the upload on this target's disk; the disk-free path,
	 * for targets whose disk is not writable, is StartPlaybackFromMemory instead.
	 */
	bool SaveUploadedRecording(const FString& BaseName, const TArray<uint8>& Bytes, FString& OutPath, FString& OutError);

	/**
	 * Per-event live feed for tools: one batch per frame of "[REC] {...}" /
	 * "[PLAY] {...}" lines (the recording file's own JSON schema), plus how many
	 * events were dropped over the per-frame cap. Collection only runs while a
	 * consumer keeps calling NotifyFeedConsumerActive, so idle and unattended
	 * processes pay nothing.
	 *
	 * These are single-cast delegates the service may fire during its own
	 * teardown (the destructor calls EndRecordingStream). Bind them with a weak
	 * method (BindSP / CreateWeakLambda) so a consumer destroyed before the
	 * service cannot be called on freed memory; a raw binding must be detached
	 * before the consumer dies.
	 */
	DECLARE_DELEGATE_TwoParams(FOnReplayEventFeedBatch, const TArray<FString>& /*Lines*/, int32 /*DroppedCount*/);

	FOnReplayEventFeedBatch& OnEventFeedBatch()
	{
		return EventFeedBatchDelegate;
	}

	/** Keeps feed collection alive for a few seconds; the message endpoint calls this on every status poll. */
	void NotifyFeedConsumerActive();

	/**
	 * Streamed-recording delegates (fired on the game thread) for the
	 * Insights-style "target streams, requester writes the file" mode. Begin
	 * carries the target-authored header line; each Batch carries a contiguous
	 * Serial and that frame's raw event lines; End reports the last Serial and
	 * total line count so the requester can detect a missing batch. The message
	 * endpoint binds these and forwards to the requesting tool.
	 */
	DECLARE_DELEGATE_TwoParams(FOnRecordingStreamBegin, const FGuid& /*StreamId*/, const FString& /*HeaderLine*/);
	DECLARE_DELEGATE_ThreeParams(FOnRecordingStreamBatch, const FGuid& /*StreamId*/, uint64 /*Serial*/, const TArray<FString>& /*Lines*/);
	DECLARE_DELEGATE_FourParams(FOnRecordingStreamEnd, const FGuid& /*StreamId*/, uint64 /*FinalSerial*/, int32 /*TotalLines*/, bool /*bAnyBatches*/);

	FOnRecordingStreamBegin& OnRecordingStreamBegin() { return RecordingStreamBeginDelegate; }
	FOnRecordingStreamBatch& OnRecordingStreamBatch() { return RecordingStreamBatchDelegate; }
	FOnRecordingStreamEnd& OnRecordingStreamEnd() { return RecordingStreamEndDelegate; }

private:
	FInputReplayService();

	void Tick();

	/** Exclusive playback: swallow real hardware input while the file plays. Direct (input-thread-off) mode only. */
	void ApplyConsumeRealInput();
	void ClearConsumeRealInput();

	bool IsFeedCollectionActive() const;
	void CollectFeedLine(const FString& Line);
	void FlushFeedBatch();

	/** Streaming-recording collection (uncapped/ungated, unlike the live feed). */
	void CollectStreamLine(const FString& Line);
	void FlushStreamBatch();
	void EndRecordingStream();

	enum class EPendingReplayAction : uint8
	{
		None,
		Record,
		Playback,
	};

	/** Immediate starts, invoked directly (zero delay) or when a countdown elapses. */
	bool BeginRecordingNow(const FString& Path, const FInputReplayStartOptions& Options, FString& OutMessage);
	bool BeginPlaybackNow(const FString& Path, FString& OutMessage);

	void ArmPendingAction(EPendingReplayAction Action, const FString& Path, const FInputReplayStartOptions& Options);
	void CancelPendingAction();
	void TickPendingAction();
	double GetPendingRemainingSeconds() const;

	/**
	 * Countdown progress bar shown in the game viewport (when one exists) while
	 * a delayed start counts down or a duration-limited recording runs. Created
	 * and removed by UpdateCountdownOverlay from Tick, so a viewport that
	 * appears later (e.g. PIE starting mid-countdown) still gets the bar.
	 */
	void UpdateCountdownOverlay();
	void ShowCountdownOverlay();
	void RemoveCountdownOverlay();

	FString ResolveRecordingPath(const FString& FileName, bool bGenerateWhenEmpty) const;

public:
	/** Public for TUniquePtr's deleter; construction stays behind Get(). */
	~FInputReplayService();

private:
	TUniquePtr<FInputReplayRecorder> Recorder;

	TUniquePtr<FInputReplayPlayer> Player;

	/** Consume-only wrapper installed when playback wants exclusivity and no recording wrapper exists to reuse. */
	TSharedPtr<FInputReplayRecordingMessageHandler> ConsumeOnlyWrapper;

	bool bConsumeAppliedToRecorderWrapper = false;

	FOnReplayEventFeedBatch EventFeedBatchDelegate;

	TArray<FString> PendingFeedLines;

	int32 PendingFeedDropped = 0;

	/** FPlatformTime::Seconds of the last NotifyFeedConsumerActive; 0 = never. */
	double LastFeedInterestSeconds = 0.0;

	EPendingReplayAction PendingAction = EPendingReplayAction::None;
	FString PendingFile;
	FInputReplayStartOptions PendingOptions;
	double PendingStartPlatformSeconds = 0.0;

	/** Non-zero while the active recording should auto-stop after this many seconds. */
	float ActiveRecordingDurationSeconds = 0.0f;

	TSharedPtr<SWidget> CountdownOverlay;

	// Streamed-recording state (the current recording streams to a requester
	// rather than writing a file). Game-thread owned.
	FOnRecordingStreamBegin RecordingStreamBeginDelegate;
	FOnRecordingStreamBatch RecordingStreamBatchDelegate;
	FOnRecordingStreamEnd RecordingStreamEndDelegate;

	bool bStreamingRecording = false;
	FGuid StreamRecordingId;
	uint64 StreamNextSerial = 0;
	int32 StreamTotalLines = 0;
	bool bStreamAnyBatches = false;
	TArray<FString> PendingStreamLines;
};
