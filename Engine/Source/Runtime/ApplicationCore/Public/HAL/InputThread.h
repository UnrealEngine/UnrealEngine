// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

class IConsoleVariable;

APPLICATIONCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogInputThread, Log, All);

namespace UE::InputThread::PauseReasons
{
	/** Held by FInputThread itself while the game thread runs at or above the input.Thread.PauseAtGameThreadHz threshold. */
	APPLICATIONCORE_API extern const FName GameThreadFrameRate;
}

/** What the input thread is doing with its own device polling right now. See FInputThreadDebugState. */
enum class EInputThreadPollMode : uint8
{
	/** The thread is not running. */
	Stopped,
	/** Polling the input-thread-safe devices at input.Thread.Hz. */
	Polling,
	/** A poll pause is in effect and the game thread keeps polling, so the thread sleeps. */
	Paused,
	/** Paused, but the game thread has gone without a poll for longer than its grace period, so the thread polls in its place (input.Thread.HitchWatchdog). */
	WatchdogPolling,
};

/** How input.Thread.ForcePollState overrides the poll pause requests. */
enum class EInputThreadForcedPollState : uint8
{
	/** The requests decide (-1, the default). */
	None,
	/** Paused whatever the requests say (0). */
	Paused,
	/** Polling whatever the requests say (1). */
	Polling,
};

APPLICATIONCORE_API const TCHAR* LexToString(EInputThreadPollMode Mode);
APPLICATIONCORE_API const TCHAR* LexToString(EInputThreadForcedPollState State);

/** One poll pause request reason and how many times it is currently held. */
struct FInputThreadPollPauseRequest
{
	FName Reason;
	int32 Count = 0;
};

/**
 * A snapshot of the input thread for debug displays and logs: whether it runs, whether and why its polling is paused,
 * and how the game thread's polling compares. Taken by FInputThread::GetDebugState on the game thread; the rates and
 * ages are the values the thread published most recently.
 */
struct FInputThreadDebugState
{
	/** FInputThread::IsRunning. */
	bool bThreadRunning = false;
	/** input.UseInputThread. When set with the thread not running, the process does not allow the thread (headless, commandlet, platform). */
	bool bThreadWanted = false;
	/** input.Thread.Hz. */
	int32 TickHz = 0;

	EInputThreadPollMode PollMode = EInputThreadPollMode::Stopped;
	EInputThreadForcedPollState ForcedPollState = EInputThreadForcedPollState::None;
	/** FInputThread::IsPollingPaused: the requests and the forced state combined. */
	bool bPollingPaused = false;
	/** Every held reason with its count. Still listed while input.Thread.ForcePollState overrides them. */
	TArray<FInputThreadPollPauseRequest> PauseRequests;

	/** The frame rate at or above which the game thread's polls pause the thread's; 0 when that pause is off. */
	int32 PauseAtGameThreadHz = 0;
	/** Whether PauseAtGameThreadHz is derived from input.Thread.Hz (input.Thread.PauseAtGameThreadHz -1) rather than set explicitly. */
	bool bPauseThresholdFromTickHz = false;
	/** The frame rate below which a frame-rate pause is released. */
	int32 ResumeBelowGameThreadHz = 0;
	/** Median game thread frame rate over the last measured window; 0 until a window has been measured. */
	double GameThreadMedianHz = 0.0;

	/** Seconds since the game thread last polled the devices; negative when it never has. */
	double LastGameThreadPollAgeSeconds = -1.0;
	/** Seconds since the input thread last polled the devices; negative when it never has. */
	double LastInputThreadPollAgeSeconds = -1.0;
	/** Input thread polls over its last whole second, and how many of those were hitch watchdog polls. */
	int32 InputThreadPollsPerSecond = 0;
	int32 WatchdogPollsPerSecond = 0;

	/** input.Thread.HitchWatchdog, and how long the game thread may go without polling before the watchdog polls. */
	bool bHitchWatchdogEnabled = false;
	double HitchWatchdogGraceSeconds = 0.0;

	/** The whole state on one line, for logs. */
	APPLICATIONCORE_API FString ToString() const;
};

/**
 * Dedicated input thread and the coordinator for the whole multi-threaded input pipeline.
 *
 * When enabled, FInputThread:
 *   1. installs the FMultiThreadedInputMessageHandler proxy + game-thread consumer on the platform
 *      application (via GenericApplication::InitializeInputProcessing), so device input is captured
 *      and fanned through FGenericPlatformInputPump instead of dispatched synchronously, and
 *   2. spawns the FRunnableThread that calls FGenericPlatformInputPump::PollAllDevices() at input.Thread.Hz to tick
 *      InputThreadSafe devices ahead of the game frame.
 *
 * Enable the input thread with:
 *   - Console: input.UseInputThread 0/1   (takes effect immediately)
 *   - Command line: -InputThread or -NoInputThread
 *   - C++: FInputThread::SetUseInputThread(bool)
 *   - Ini files (e.g. DefaultEngine.ini [ConsoleVariables] section) before engine init
 *
 * Three layers decide what the thread does, each subordinate to the one above it:
 *   1. input.UseInputThread: whether the thread and the proxy pipeline exist at all. Off, the game thread polls every
 *      device itself and nothing below applies.
 *   2. Poll pause requests (AddPollPauseRequest, named by reason): while the thread exists, whether it polls at
 *      input.Thread.Hz or sleeps because other polls already cover the devices (input.Thread.PauseAtGameThreadHz, the
 *      physics step's pre-drain poll). The pipeline stays up either way.
 *   3. input.Thread.ForcePollState: a debug override of layer 2 only. It never starts or stops the thread.
 * GetDebugState / input.Thread.DumpState / ShowDebug InputThread report all three.
 */
class FInputThread final
{
public:
	/**
	 * Spawn the input thread if possible and requested
	 */
	APPLICATIONCORE_API static void Startup();

	/** Signal the thread to stop and join it. Safe to call when not running (no-op). */
	APPLICATIONCORE_API static void Shutdown();

	/**
	 * Returns true if the input thread is currently running right now
	 */
	APPLICATIONCORE_API static bool IsRunning();

	/** True on the input thread while it runs. False on every other thread, and everywhere while it is stopped. */
	APPLICATIONCORE_API static bool IsInInputThread();

	/**
	 * Pauses the input thread's own device polling while any request is held, for when other polls already cover the
	 * devices: a consumer that polls them itself right before it drains (the physics step's pre-drain poll), or a game
	 * thread at or above input.Thread.PauseAtGameThreadHz, which holds a request of its own. The thread then sleeps
	 * instead of polling at input.Thread.Hz, and the game thread polls the input-thread-safe devices before every
	 * frame's drain, whatever input.Thread.GameThreadTopUpPoll says. If the game thread stops polling, as in a hitch,
	 * the thread polls in its place until it is back (input.Thread.HitchWatchdog). The pipeline stays up, IsRunning()
	 * stays true, and async input consumers keep receiving input throughout.
	 *
	 * Reason names each request so the debug state (GetDebugState, input.Thread.DumpState, ShowDebug InputThread) can say
	 * who holds the pause. Pick a name that is unique to the caller and searchable in code, like CommonInput's input type
	 * filter reasons. The same reason may be added more than once; it is counted. Pair every Add with a Remove of the
	 * same reason. Game thread only.
	 */
	APPLICATIONCORE_API static void AddPollPauseRequest(FName Reason);
	APPLICATIONCORE_API static void RemovePollPauseRequest(FName Reason);

	/**
	 * True while the thread's own polling is paused: a request is held, or input.Thread.ForcePollState forces it. Any thread.
	 * Off the game thread this is a hint for the current pass only; the next game-thread tick may change it.
	 */
	APPLICATIONCORE_API static bool IsPollingPaused();

	/** Snapshot of the thread, its pause requests and its pacing, for debug displays and logs. Game thread only. */
	APPLICATIONCORE_API static FInputThreadDebugState GetDebugState();

	/**
	 * Runtime toggle for enabling/disabling if the input thread is running
	 */
	APPLICATIONCORE_API static void SetUseInputThread(bool bInUseInputThread);

	/**
	 * Scoped suspend of the input thread. On construction this type will stop the input thread,
	 * and on destruction it will flag to resume the thread.
	 *
	 * Useful for any changes to the app's message handler or other game thread driven logic which
	 * would require a modification of state that the input thread shares
	 */
	class FScopedSuspend
	{
	public:
		APPLICATIONCORE_API FScopedSuspend();
		APPLICATIONCORE_API ~FScopedSuspend();

		FScopedSuspend(const FScopedSuspend&) = delete;
		FScopedSuspend& operator=(const FScopedSuspend&) = delete;

	private:
		bool bWasRunning = false;
	};

private:
	/**
	 * The runtime intent: should the dedicated input thread be running? Driven by CVar
	 * input.UseInputThread. Internal — outside code wants IsRunning() (actual state), not intent.
	 */
	APPLICATIONCORE_API static bool IsUsingInputThread();

	/**
	 * True when threaded input is both wanted (IsUsingInputThread) and allowed for this process
	 * (ShouldCreateInputThread). The single internal condition that gates the whole pipeline — the
	 * proxy + game-thread consumer are installed exactly when this is true, alongside the thread.
	 * Internal to ReconcileInputPipeline; outside code wants IsRunning().
	 */
	APPLICATIONCORE_API static bool IsInputPipelineEnabled();

	/**
	 * Decides whether the dedicated input thread may be created for this process.
	 * Returns false (and logs the reason to LogInputThread) for headless, commandlet, or
	 * unattended-without-input processes. Consulted in addition to IsUsingInputThread().
	 */
	APPLICATIONCORE_API static bool ShouldCreateInputThread();

	/**
	 * Reconcile the whole pipeline with IsInputPipelineEnabled(): when enabled, install the proxy
	 * (on the current FGenericPlatformInputPump application) then spawn the thread; when disabled, stop the thread
	 * then uninstall the proxy. Ordering keeps the device-handler rebind off-thread-safe. Idempotent.
	 * Game thread only.
	 */
	APPLICATIONCORE_API static void ReconcileInputPipeline();

	/** Spawn the runnable if wanted and not already running. Game thread only. */
	APPLICATIONCORE_API static void StartThreadIfWanted();

	/** Stop and join the runnable if running. Game thread only. */
	APPLICATIONCORE_API static void StopThread();

	/** CVar sink for input.UseInputThread: reconciles the thread's existence with the new value. */
	APPLICATIONCORE_API static void OnUseInputThreadChanged(IConsoleVariable* Variable);
};
