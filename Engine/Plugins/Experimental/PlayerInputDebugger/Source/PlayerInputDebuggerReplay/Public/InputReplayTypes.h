// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "GenericPlatform/GenericPlatformInputEvent.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

/**
 * One input event on a replay timeline.
 *
 * The payload is the engine's own multi-threaded-input event taxonomy
 * (FInputEventPayload), so recording and playback convert losslessly by
 * construction: whatever FGenericApplicationMessageHandler call produced the
 * event, DispatchEvent can re-issue the identical call.
 *
 * TimeSeconds is wall-clock time relative to the start of the recording,
 * captured on the producing thread (FPlatformTime::Cycles64 at enqueue/call
 * time). Playback schedules against elapsed wall time, never frame count, so a
 * recording made at 240Hz replays the same event sequence on a 30Hz client.
 */
struct FInputReplayEvent
{
	double TimeSeconds = 0.0;

	EInputEventChannel Channel = EInputEventChannel::Platform;

	FInputEventPayload Payload;

	/**
	 * Desktop-space cursor position snapshot for events whose payload carries no
	 * position (MouseMove, CursorSet, and the position-less mouse button
	 * overloads). Slate resolves those against the live OS cursor, so playback
	 * must restore the cursor before dispatching them. Unset when the recording
	 * source could not sample the cursor.
	 */
	TOptional<FVector2D> CursorSnapshot;

	/**
	 * Whether the recorded payload targeted a platform window (MouseDown /
	 * MouseDoubleClick / TouchStarted carry a TSharedPtr<FGenericWindow> that
	 * cannot be persisted). Playback resolves the active top-level window when
	 * this is set.
	 */
	bool bHadWindow = false;
};

/** Fired on the game thread for each event a recorder captures or a player dispatches. */
DECLARE_DELEGATE_OneParam(FOnInputReplayEvent, const FInputReplayEvent&);

/** Metadata line written at the top of every recording file. */
struct FInputReplayFileHeader
{
	/** Bump when the serialized schema changes shape. */
	static constexpr int32 CurrentVersion = 1;

	int32 Version = CurrentVersion;

	FString BuildVersion;

	FString Platform;

	/** ISO-8601 UTC time the recording started. Informational only. */
	FString RecordedAtUtc;

	/** Whether the dedicated input thread (input.UseInputThread) was running when the recording started. */
	bool bInputThreadWasRunning = false;

	/** Primary display size at record time, for diagnosing coordinate mismatches on playback. */
	FIntPoint PrimaryDisplaySize = FIntPoint::ZeroValue;
};

/** Aggregate state exposed to console commands and the debugger UI. */
struct FInputReplayStatus
{
	enum class EState : uint8
	{
		Idle,
		Recording,
		Playing,
		/** A start delay is counting down; File names what will start. */
		PendingRecord,
		PendingPlayback,
	};

	EState State = EState::Idle;

	FString File;

	double ElapsedSeconds = 0.0;

	int32 EventCount = 0;

	int32 EventsDispatched = 0;

	/** True when the recorder is sourcing events from the input-thread pipeline rather than the direct handler wrapper. */
	bool bPipelineSource = false;

	/** Pending states only: countdown until the deferred start fires. */
	float PendingDelayRemainingSeconds = 0.0f;
	float PendingDelayTotalSeconds = 0.0f;

	/** Recording with an auto-stop duration only: countdown until the recording stops itself. */
	float AutoStopRemainingSeconds = 0.0f;
	float AutoStopTotalSeconds = 0.0f;
};
