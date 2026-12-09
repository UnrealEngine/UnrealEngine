// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "InputReplayTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"

class FGenericWindow;
class FInputReplayPollDevice;
class GenericApplication;

/**
 * Replays a recorded input file onto the live application.
 *
 * Scheduling is pure wall-clock: each Tick() dispatches every event whose
 * recorded timestamp has been reached, in file order (the loader stable-sorts
 * by timestamp so the Platform- and Game-channel streams interleave the way
 * they arrived). Frame rate only affects how many events batch into one tick,
 * exactly as it would for real hardware feeding a slow client.
 *
 * Events are dispatched into the application's CURRENT top-level message
 * handler under the recorded producer channel, which makes playback
 * input-thread agnostic by construction:
 *
 *  - input thread ON: the installed handler is FMultiThreadedInputMessageHandler,
 *    so injected events take the same queue -> unconditional-Platform-drain /
 *    guarded-Game-drain path as real input (gamepad suppression during modals
 *    and focus loss behaves identically), and any recording consumers see
 *    them - which is what makes the record-of-playback echo test work.
 *
 *  - input thread OFF: the handler is Slate (possibly wrapped by the
 *    recorder), and dispatch is synchronous, exactly like a real device.
 *
 * Every dispatch runs inside FInputReplayInjectionScope so a consume-real-input
 * wrapper passes injected events through, and pressed keys/buttons/touches are
 * tracked so Stop() can synthesize releases instead of leaving stuck input.
 */
class FInputReplayPlayer
{
public:
	struct FPlaybackOptions
	{
		float TimeScale = 1.0f;

		bool bLoop = false;

		/**
		 * Remap recorded PlatformUserId/InputDeviceId onto this machine's primary
		 * user + default device, so gamepad input recorded from any pairing lands
		 * on local player 0. Off = replay ids verbatim.
		 */
		bool bRemapToPrimaryUser = true;

		/**
		 * Feed recorded gamepad events (game channel analog, button and motion) through a virtual input device
		 * instead of dispatching them at the start of the frame. Each event then enters the pipeline when the next
		 * device poll samples it, on whichever thread polls first, as it would from a real gamepad. Use this to
		 * measure device sampling latency; all other events still dispatch from Tick().
		 */
		bool bInjectAtDevicePoll = false;
	};

	~FInputReplayPlayer();

	/**
	 * Parses FilePath and holds the events ready without dispatching, so a
	 * deferred start can fail fast at command time instead of silently when the
	 * countdown elapses. Returns false (with OutError set) on load failure.
	 */
	bool LoadFile(const FString& FilePath, const FPlaybackOptions& InOptions, FString& OutError);

	/**
	 * Like LoadFile but from in-memory JSONL content instead of a file - used to
	 * play a recording uploaded from a tool WITHOUT writing it to the target's
	 * disk (required for consoles whose disk is not writable). SourceLabel is
	 * only for status/messages.
	 */
	bool LoadFromContent(const FString& Content, const FString& SourceLabel, const FPlaybackOptions& InOptions, FString& OutError);

	/** Starts dispatching the events held by the last successful LoadFile. */
	bool StartLoaded(FString& OutError);

	/** LoadFile + StartLoaded. */
	bool LoadAndPlay(const FString& FilePath, const FPlaybackOptions& InOptions, FString& OutError);

	/** Stops playback and releases any inputs the recording left held down. Safe to call when idle. */
	void Stop();

	bool IsPlaying() const
	{
		return bPlaying;
	}

	/** Game-thread per-frame pump: dispatches all due events. */
	void Tick();

	const FString& GetFilePath() const
	{
		return FilePath;
	}

	double GetElapsedSeconds() const;

	int32 GetEventCount() const
	{
		return Events.Num();
	}

	int32 GetDispatchedCount() const
	{
		return DispatchedCount;
	}

	const FInputReplayFileHeader& GetHeader() const
	{
		return Header;
	}

	/** Fired (game thread) after each event is dispatched; the service forwards these to the live event feed. */
	FOnInputReplayEvent OnEventDispatched;

private:
	/** Shared parse/sort/store for LoadFile and LoadFromContent. */
	bool LoadFromLines(const TArray<FString>& Lines, const FString& SourceLabel, const FPlaybackOptions& InOptions, FString& OutError);

	void DispatchEvent(const FInputReplayEvent& Event);

	/** Synthesize release events for everything currently tracked as held. */
	void ReleaseHeldInputs();

	void ResolveUserAndDevice(FPlatformUserId& InOutUser, FInputDeviceId& InOutDevice) const;

	/** Active top-level window's native window, for payloads recorded against a window. */
	TSharedPtr<FGenericWindow> ResolveTargetWindow() const;

	void MoveCursorTo(const FVector2D& Position) const;

	/** Whether Event is fed through PollDevice rather than dispatched from Tick, under the current options. */
	bool IsDevicePollEvent(const FInputReplayEvent& Event) const;

	/** Hands the device-polled events to PollDevice, creating and registering it with the application on first use. */
	bool StartDevicePlayback(FString& OutError);

	TArray<FInputReplayEvent> Events;

	FInputReplayFileHeader Header;

	FPlaybackOptions Options;

	FString FilePath;

	uint64 StartCycles = 0;

	int32 NextEventIndex = 0;

	int32 DispatchedCount = 0;

	bool bPlaying = false;

	/** True while Tick is inside the dispatch loop; mutations must defer (see Stop). */
	bool bDispatching = false;

	/** Set when Stop was requested from inside a dispatched event; honored at the next Tick. */
	bool bStopRequested = false;

	// Held-input tracking (post-remap ids) so Stop() releases what playback pressed.
	TMap<int32, uint32> HeldKeys;
	TSet<int32> HeldMouseButtons;
	TSet<TTuple<FName, int32, int32>> HeldControllerButtons;
	TMap<int32, TTuple<FVector2D, int32, int32>> HeldTouches;

	/** Virtual input device for bInjectAtDevicePoll. Once registered, the application keeps it for the rest of the process. */
	TSharedPtr<FInputReplayPollDevice> PollDevice;

	/** Application PollDevice is registered with, so a replaced application gets a fresh device. */
	TWeakPtr<GenericApplication> PollDeviceApplication;
};
