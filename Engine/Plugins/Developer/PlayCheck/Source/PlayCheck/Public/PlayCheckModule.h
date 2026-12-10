// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Containers/Ticker.h"
#include "Engine/EngineBaseTypes.h"
#include "PlayCheckBurstManager.h"

#define UE_API PLAYCHECK_API

class FPlayCheckConsoleCommands;
class FPlayCheckDriveManager;
class FPlayCheckInputDisplay;
class FPlayCheckNearClipArbiter;
class FPlayCheckOverlayRegistry;
class FPlayCheckRenderModes;
class FPlayCheckScreenshots;
class FPlayCheckStills;
class FPlayCheckSessionControl;
class FPlayCheckStagedView;

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogPlayCheck, Log, All);

// True while the screenshot-request-to-pixels join diagnostic is armed (cvar
// `capture.JoinDiagnostics`, default 0). It exists because the relationship between the tick a
// frame is REQUESTED on -- where its filename is recorded -- and the draw whose pixels land in that
// file, where both clocks and its camera sample are now read, was asserted in prose for two phases
// and never measured. When armed, both capture paths log the engine frame counter at every
// point in that chain, so the offset can be read straight out of a run's log instead of inferred
// from the manifest the join itself writes.
UE_API bool IsPlayCheckJoinDiagnosticsEnabled();

// The most players one Realtime run may film (cvar `capture.RealtimeMaxEncoders`, default 8). Each filmed player
// takes its own NVENC session, and NVIDIA limits concurrent sessions per system, shared with every other encoder
// user on the machine; a Realtime run over this is refused before any recorder starts.
UE_API int32 GetPlayCheckRealtimeMaxEncoders();

// Fires on the game thread once a watched run's result has been drained. The result is passed by
// const ref and not retained, so a handler that needs it beyond the callback must copy it. A run with
// no result to drain -- the module shutting down, or a result that could not be collected -- fires it
// too, with a synthetic failed result: RunToken, bSuccess false, FailureReason (module_shutdown or
// result_unavailable) and Mp4Status set, and an empty OutputDirectory, ManifestPath and Tag.
DECLARE_MULTICAST_DELEGATE_OneParam(FOnPlayCheckCaptureCompleted, const FPlayCheckBurstResult& /*Result*/);

// Owns the single FPlayCheckBurstManager and FPlayCheckDriveManager, ticks both, and aborts an
// in-flight capture or drive when its world goes away. Everything that drives a capture -- the
// subsystem, the toolsets, the console commands, and any script bindings a project layers on top -- goes through Get() rather
// than owning a manager of its own: the capture engages process-global state (fixed timestep,
// editor throttling) that only makes sense with one owner.
class FPlayCheckModule : public IModuleInterface
{
public:
	// Out-of-line: eight of the TUniquePtr members below, the drive manager, the overlay registry, the input display, the
	// near clip arbiter, the render modes, the session control, the screenshots and the console commands, hold
	// forward-declared types, and the deleter needs them complete. Defining these in the .cpp is what keeps those headers out of this one.
	FPlayCheckModule();
	virtual ~FPlayCheckModule() override;

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// The process-wide capture manager. Asserts rather than returning null, so a caller that can run
	// while the module is not loaded -- during engine teardown, say -- asks IsAvailable() first. Not
	// every caller needs a world: capture.status and capture.stop, and the
	// subsystem's state queries all reach it without one.
	static UE_API FPlayCheckBurstManager& Get();

	// False before StartupModule / after ShutdownModule. Lets a caller that runs during teardown
	// (a script coroutine draining, a console command racing shutdown) check before calling Get().
	static bool IsAvailable();

	// The process-wide pawn driver, ticked after the world tick. Asserts like Get().
	static UE_API FPlayCheckDriveManager& GetDriveManager();

	// The process-wide registry of PlayCheck's own on-screen overlays, which show-UI captures leave out of
	// saved frames (PlayCheckOverlayRegistry.h). Asserts like Get().
	static UE_API FPlayCheckOverlayRegistry& GetOverlayRegistry();

	// The live input display: the Deck in every driven player's own window (PlayCheckInputDisplay.h, private to this
	// module). Ticked right after the drive manager. Asserts like Get().
	static FPlayCheckInputDisplay& GetInputDisplay();

	// The single owner of the engine-wide near clip plane the staged shots of every player share
	// (PlayCheckNearClipArbiter.h, private to this module). Asserts like Get().
	static FPlayCheckNearClipArbiter& GetNearClipArbiter();

	// Draws staged shots in their players' viewports (PlayCheckStagedView.h, private to this module). Registered with the
	// engine on first use, since the module starts before the engine does. Asserts like Get().
	static FPlayCheckStagedView& GetStagedView();

	// The per-client render modes of the play session (PlayCheckRenderModes.h, private to this module; callers
	// outside it go through UE::PlayCheck::SetRenderMode). Asserts like Get().
	static FPlayCheckRenderModes& GetRenderModes();

	// Starting and stopping play sessions and placing client windows (PlayCheckSessionControl.h, private to this module;
	// callers outside it go through UE::PlayCheck::StartSession and the rest in PlayCheckSessionTypes.h). Asserts like Get().
	static FPlayCheckSessionControl& GetSessionControl();

	// The process-wide screenshot requests (PlayCheckScreenshots.h), ticked after the capture manager. Asserts like Get().
	static UE_API FPlayCheckScreenshots& GetScreenshots();

	// Stills and contact sheets decoded from a finished recording (PlayCheckStills.h). Asserts like Get().
	static UE_API FPlayCheckStills& GetStills();

	// Ask the module to drain `RunToken`'s result when it lands and broadcast OnCaptureCompleted().
	//
	// A finished run's result waits under its token until someone consumes it via TryConsumeResult; it
	// does not block the next capture, which sets it aside. A caller that can park a coroutine may poll
	// the token and consume it itself. Callers with nothing to poll with -- Blueprint, Python, console, automation --
	// hand the token here instead and the module's tick does the draining. Tokens are only ever
	// watched by explicit request, so a self-polling caller is untouched and the two consumption
	// models cannot race over one token.
	static void WatchToken(const uint64 RunToken);

	// Whether `RunToken` was handed to WatchToken and has not been delivered yet.
	static bool IsWatching(const uint64 RunToken);

	// End `RunToken` automatically `Seconds` of wall-clock time after this call. Measured against the
	// platform clock, not summed engine frame deltas: a hitch in the frame that armed it (a blocking
	// compose, a load) arrives as one huge delta that used to spend the whole window on the next tick,
	// so a 3 s realtime run filmed one frame. A Fixed run is not armed here: it stops on its exact frame
	// target (FPlayCheckBurstOptions::StopAfterFrames) inside the capture engine instead. Lets a caller with no way to sleep
	// -- a console one-liner, a Blueprint node, a Python call -- express a fixed-length capture as a
	// single action. The countdown rides this module's tick so console and subsystem share one
	// implementation. A run that ends another way first leaves the countdown to fire into a stale
	// token, which RequestEnd refuses harmlessly; only a world teardown clears it early. While the run
	// is still discarding warm-up frames the countdown waits, for at most MaxAutoStopWarmupWaitSeconds,
	// so its seconds are filmed seconds.
	static void ArmAutoStop(const uint64 RunToken, const float Seconds);

	static FOnPlayCheckCaptureCompleted& OnCaptureCompleted();

private:
	bool OnTick(const float DeltaTime);
	void OnWorldBeginTearDown(UWorld* World);
	void OnWorldTickStart(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	void DrainWatchedTokens();
	void TickAutoStop();

	// Tell RunToken's watcher its run ended with no result to deliver, as a failed result carrying
	// Reason, through the same broadcast a finished run uses -- so no await on it can hang.
	void BroadcastUndeliveredRun(const uint64 RunToken, const TCHAR* const Reason);

	TUniquePtr<FPlayCheckBurstManager> CaptureBurstManager;
	TUniquePtr<FPlayCheckDriveManager> DriveManager;
	TUniquePtr<FPlayCheckOverlayRegistry> OverlayRegistry;
	TUniquePtr<FPlayCheckInputDisplay> InputDisplay;
	TUniquePtr<FPlayCheckNearClipArbiter> NearClipArbiter;
	// Shared because the engine's extension list holds it weakly.
	TSharedPtr<FPlayCheckStagedView, ESPMode::ThreadSafe> StagedView;
	TUniquePtr<FPlayCheckRenderModes> RenderModes;
	TUniquePtr<FPlayCheckSessionControl> SessionControl;
	TUniquePtr<FPlayCheckScreenshots> Screenshots;
	TUniquePtr<FPlayCheckStills> Stills;
	TArray<uint64> WatchedTokens;
	FOnPlayCheckCaptureCompleted CaptureCompletedDelegate;

	// Armed auto-stop. 0 = nothing armed.
	uint64 AutoStopToken = 0;
	// FPlatformTime::Seconds() at which the armed run is ended.
	double AutoStopDeadlineSeconds = 0.0;
	// The armed length, when it was armed, and whether its countdown is waiting for the run's warm-up.
	double AutoStopSeconds = 0.0;
	double AutoStopArmedAtSeconds = 0.0;
	bool bAutoStopWaitingForWarmup = false;
	static constexpr double MaxAutoStopWarmupWaitSeconds = 10.0;
	TUniquePtr<FPlayCheckConsoleCommands> ConsoleCommands;
	FTSTicker::FDelegateHandle TickDelegateHandle;
	FDelegateHandle WorldTearDownHandle;
	FDelegateHandle WorldTickStartHandle;

	static FPlayCheckModule* Instance;
};

#undef UE_API
