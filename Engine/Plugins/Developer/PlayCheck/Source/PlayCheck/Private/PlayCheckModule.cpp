// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckModule.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckConsoleCommands.h"
#include "PlayCheckDriveManager.h"
#include "PlayCheckInputDisplay.h"
#include "PlayCheckLightingSettle.h"
#include "PlayCheckNearClipArbiter.h"
#include "PlayCheckOverlayRegistry.h"
#include "PlayCheckRenderModes.h"
#include "PlayCheckScreenshots.h"
#include "PlayCheckStills.h"
#include "PlayCheckSessionControl.h"
#include "PlayCheckStagedView.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "RenderingThread.h"

DEFINE_LOG_CATEGORY(LogPlayCheck);

static TAutoConsoleVariable<int32> CVarPlayCheckJoinDiagnostics(
	TEXT("capture.JoinDiagnostics"),
	0,
	TEXT("Log the screenshot-request-to-pixels join for every captured frame.\n")
	TEXT("0: off (default).\n")
	TEXT("1: on. Two plugin-side log points on the screenshot paths -- the engine frame counter and ")
	TEXT("both clocks at the request, then again at each viewport draw whose pixels are about to be ")
	TEXT("read into that file. More than one 'join drawn' line for a frame is meaningful, not noise: ")
	TEXT("it means another viewport was drawn with the request still pending, which is how an editor ")
	TEXT("viewport comes to win a capture's screenshot. The realtime path logs the render-thread ")
	TEXT("frame counter the backbuffer was grabbed on against the game-thread frame counter its ")
	TEXT("filename was minted on. The engine's own 'Tracing Screenshot' line is the independent ")
	TEXT("third instrument and is NOT gated by this cvar. Costs nothing when off."),
	ECVF_Default);

bool IsPlayCheckJoinDiagnosticsEnabled()
{
	return CVarPlayCheckJoinDiagnostics.GetValueOnGameThread() != 0;
}

static TAutoConsoleVariable<int32> CVarPlayCheckRealtimeMaxEncoders(
	TEXT("capture.RealtimeMaxEncoders"),
	8,
	TEXT("The most players one Realtime capture may film at once. Each filmed player records through its own ")
	TEXT("NVENC hardware encoder session. NVIDIA's application note limits non-qualified GPUs to 8 concurrent ")
	TEXT("sessions per system (its support matrix lists 12 for some GeForce cards), and the limit is shared with ")
	TEXT("every other NVENC user on the machine -- OBS, Teams, Pixel Streaming, another editor. A Realtime run ")
	TEXT("naming more players is refused before any recorder starts. Fixed and Dilation timing encode in software ")
	TEXT("after the run and have no such limit."),
	ECVF_Default);

int32 GetPlayCheckRealtimeMaxEncoders()
{
	// At least one, so a single-player Realtime run is never refused.
	return FMath::Max(1, CVarPlayCheckRealtimeMaxEncoders.GetValueOnGameThread());
}

IMPLEMENT_MODULE(FPlayCheckModule, PlayCheck)

FPlayCheckModule* FPlayCheckModule::Instance = nullptr;

FPlayCheckModule::FPlayCheckModule() = default;
FPlayCheckModule::~FPlayCheckModule() = default;

void FPlayCheckModule::StartupModule()
{
	Instance = this;
	// The settle service's state outlives an unload in the same process; a reload accepts requests again.
	UE::PlayCheck::LightingSettle::Startup();

	CaptureBurstManager = MakeUnique<FPlayCheckBurstManager>();
	DriveManager = MakeUnique<FPlayCheckDriveManager>();
	OverlayRegistry = MakeUnique<FPlayCheckOverlayRegistry>();
	InputDisplay = MakeUnique<FPlayCheckInputDisplay>();
	NearClipArbiter = MakeUnique<FPlayCheckNearClipArbiter>();
	RenderModes = MakeUnique<FPlayCheckRenderModes>();
	SessionControl = MakeUnique<FPlayCheckSessionControl>();
	Screenshots = MakeUnique<FPlayCheckScreenshots>();
	Stills = MakeUnique<FPlayCheckStills>();
	ConsoleCommands = MakeUnique<FPlayCheckConsoleCommands>();

	TickDelegateHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FPlayCheckModule::OnTick));

	// A capture holds process-global overrides (fixed timestep, editor throttling) and, on the
	// realtime path, a present hook into a window that is about to be destroyed. Ending PIE with a
	// capture in flight must therefore unwind it rather than leave the editor stuck in fixed
	// timestep. OnWorldBeginTearDown fires for PIE end and for level transitions alike, and needs
	// no editor module, so the same guard works in -game and in a packaged build.
	WorldTearDownHandle = FWorldDelegates::OnWorldBeginTearDown.AddRaw(
		this, &FPlayCheckModule::OnWorldBeginTearDown);
	// Before the game reads the input a drive carries on that tick: what a real player's input would have met.
	WorldTickStartHandle = FWorldDelegates::OnWorldTickStart.AddRaw(this, &FPlayCheckModule::OnWorldTickStart);

	UE_LOGF(LogPlayCheck, Log, "PlayCheck module started -- capture manager ready");
}

void FPlayCheckModule::ShutdownModule()
{
	FWorldDelegates::OnWorldBeginTearDown.Remove(WorldTearDownHandle);
	WorldTearDownHandle.Reset();
	FWorldDelegates::OnWorldTickStart.Remove(WorldTickStartHandle);
	WorldTickStartHandle.Reset();

	FTSTicker::GetCoreTicker().RemoveTicker(TickDelegateHandle);
	TickDelegateHandle.Reset();

	// Abort rather than abandon: an in-flight capture owns a running mp4 encode task and the
	// fixed-timestep/throttle overrides, and dropping the manager without unwinding would leave both
	// behind for the rest of the process's life. Unlike a world teardown, this also stops
	// a run stamping its frames or encoding its mp4, since the process it runs in is going away.
	check(CaptureBurstManager.IsValid() && DriveManager.IsValid());
	UE_LOGF(LogPlayCheck, Log, "PlayCheck shutdown: %d run(s) watched, drive manager %ls",
		WatchedTokens.Num(), DriveManager->IsIdle() ? TEXT("idle") : TEXT("busy"));

	// Before the passes below: failing the requests still waiting runs their continuations, and those passes end whatever a
	// continuation starts. Shut down in place, so a continuation or a listener of those passes that asks for a screenshot is
	// refused by the service rather than finding none.
	check(Screenshots.IsValid());
	Screenshots->Shutdown();
	// As the screenshots: the call decoding stops at its next frame, and every waiting call's continuation runs here.
	check(Stills.IsValid());
	Stills->Shutdown();

	// Fail every drive and wait, deliver the released run to its watcher, then tell every other watcher
	// nothing is coming, so no await is left waiting on a module that no longer exists. Both managers stay
	// alive until every pass is done, because those broadcasts run script listeners that may reach either
	// one -- and may start a drive or a capture, which the next pass ends and reports in turn. The tokens
	// are moved out first so the broadcasts cannot grow the array under the loop.
	constexpr int32 MaxShutdownPasses = 4;
	int32 Pass = 0;
	for (; Pass < MaxShutdownPasses
		&& (!DriveManager->IsIdle() || !WatchedTokens.IsEmpty() || !CaptureBurstManager->IsIdle()); ++Pass)
	{
		DriveManager->Shutdown();
		const uint64 ReleasedToken = CaptureBurstManager->AbortForShutdown();
		DrainWatchedTokens();
		TArray<uint64> UndeliveredTokens = MoveTemp(WatchedTokens);
		WatchedTokens.Reset();
		// A run a listener started during that drain is still live: the next pass aborts it and delivers
		// its own aborted result, so it is not reported as undelivered here.
		if (!CaptureBurstManager->IsIdle() && UndeliveredTokens.Remove(CaptureBurstManager->GetActiveRunToken()) > 0)
		{
			WatchedTokens.Add(CaptureBurstManager->GetActiveRunToken());
		}
		UE_LOGF(LogPlayCheck, Log, "PlayCheck shutdown pass %d: released token=%llu, %d undelivered",
			Pass, ReleasedToken, UndeliveredTokens.Num());
		for (const uint64 RunToken : UndeliveredTokens)
		{
			BroadcastUndeliveredRun(RunToken, TEXT("module_shutdown"));
		}
	}
	ensureMsgf(DriveManager->IsIdle() && WatchedTokens.IsEmpty() && CaptureBurstManager->IsIdle(),
		TEXT("PlayCheck shutdown: listeners kept starting drives or captures for %d passes -- the last ones are dropped un-ended"), Pass);

	// Every drive has ended, so no display is wanted; each overlay leaves its viewport and the registry, which goes next.
	check(InputDisplay.IsValid());
	InputDisplay->Reset();
	InputDisplay.Reset();

	CaptureBurstManager.Reset();
	DriveManager.Reset();
	ConsoleCommands.Reset();
	OverlayRegistry.Reset();
	// Every director has released the near clip by now, its world cleaned up before modules unload; the
	// arbiter ensures that, and puts the baseline back if one has not.
	NearClipArbiter->ReleaseAll();
	NearClipArbiter.Reset();
	// Every director has unstaged with its world; the engine drops its weak reference when this one goes. A frame still in
	// flight holds the extension too, so it finishes first and the extension is released here, on the game thread. Never
	// created when nothing was ever staged.
	if (StagedView.IsValid())
	{
		StagedView->Shutdown();
		FlushRenderingCommands();
		StagedView.Reset();
	}
	// Fails a pending StartSession or StopSession and puts back any window fields PlayCheck changed.
	SessionControl.Reset();
	// Hands every client and the managed cvars back before the module goes.
	RenderModes.Reset();
	// Shut down above; kept until nothing is left that could ask it for a screenshot.
	Screenshots.Reset();
	Stills.Reset();
	// Last, after everything above: hands the Lumen cvars back, removes its ticker and listeners, and refuses any later
	// request into the unloading module.
	UE::PlayCheck::LightingSettle::Shutdown();
	Instance = nullptr;

	UE_LOGF(LogPlayCheck, Log, "PlayCheck module shut down");
}

FPlayCheckBurstManager& FPlayCheckModule::Get()
{
	check(Instance);
	check(Instance->CaptureBurstManager.IsValid());
	return *Instance->CaptureBurstManager;
}

bool FPlayCheckModule::IsAvailable()
{
	return Instance != nullptr && Instance->CaptureBurstManager.IsValid();
}

FPlayCheckDriveManager& FPlayCheckModule::GetDriveManager()
{
	check(Instance);
	check(Instance->DriveManager.IsValid());
	return *Instance->DriveManager;
}

FPlayCheckOverlayRegistry& FPlayCheckModule::GetOverlayRegistry()
{
	check(Instance);
	check(Instance->OverlayRegistry.IsValid());
	return *Instance->OverlayRegistry;
}

FPlayCheckInputDisplay& FPlayCheckModule::GetInputDisplay()
{
	check(Instance);
	check(Instance->InputDisplay.IsValid());
	return *Instance->InputDisplay;
}

FPlayCheckNearClipArbiter& FPlayCheckModule::GetNearClipArbiter()
{
	check(Instance);
	check(Instance->NearClipArbiter.IsValid());
	return *Instance->NearClipArbiter;
}

FPlayCheckStagedView& FPlayCheckModule::GetStagedView()
{
	check(IsInGameThread());
	check(Instance);
	if (!Instance->StagedView.IsValid())
	{
		check(GEngine);
		Instance->StagedView = FSceneViewExtensions::NewExtension<FPlayCheckStagedView>();
		UE_LOGF(LogPlayCheck, Log, "PlayCheck: staged view extension registered");
	}
	return *Instance->StagedView;
}

FPlayCheckSessionControl& FPlayCheckModule::GetSessionControl()
{
	check(Instance);
	check(Instance->SessionControl.IsValid());
	return *Instance->SessionControl;
}

FPlayCheckScreenshots& FPlayCheckModule::GetScreenshots()
{
	check(Instance);
	check(Instance->Screenshots.IsValid());
	return *Instance->Screenshots;
}

FPlayCheckStills& FPlayCheckModule::GetStills()
{
	check(Instance);
	check(Instance->Stills.IsValid());
	return *Instance->Stills;
}

FPlayCheckRenderModes& FPlayCheckModule::GetRenderModes()
{
	check(Instance);
	check(Instance->RenderModes.IsValid());
	return *Instance->RenderModes;
}

void FPlayCheckModule::WatchToken(const uint64 RunToken)
{
	check(Instance);
	// A 0 token means the caller's Begin() already failed, so there is no result coming and watching
	// it would leak an entry that never resolves.
	check(RunToken != 0);
	Instance->WatchedTokens.AddUnique(RunToken);
	UE_LOGF(LogPlayCheck, Log, "watching run token=%llu for completion", RunToken);
}

bool FPlayCheckModule::IsWatching(const uint64 RunToken)
{
	check(Instance);
	return Instance->WatchedTokens.Contains(RunToken);
}

void FPlayCheckModule::ArmAutoStop(const uint64 RunToken, const float Seconds)
{
	check(Instance);
	check(RunToken != 0);
	check(Seconds > 0.0f);
	const double NowSeconds = FPlatformTime::Seconds();
	Instance->AutoStopToken = RunToken;
	Instance->AutoStopDeadlineSeconds = NowSeconds + static_cast<double>(Seconds);
	Instance->AutoStopSeconds = static_cast<double>(Seconds);
	Instance->AutoStopArmedAtSeconds = NowSeconds;
	Instance->bAutoStopWaitingForWarmup = false;
	UE_LOGF(LogPlayCheck, Log, "auto-stop armed for token=%llu in %.2fs (wall clock)", RunToken, Seconds);
}

FOnPlayCheckCaptureCompleted& FPlayCheckModule::OnCaptureCompleted()
{
	check(Instance);
	return Instance->CaptureCompletedDelegate;
}

bool FPlayCheckModule::OnTick(const float DeltaTime)
{
	// Both managers live from StartupModule until ShutdownModule, which removes this ticker first.
	check(DriveManager.IsValid() && CaptureBurstManager.IsValid() && InputDisplay.IsValid());
	DriveManager->Tick();
	// Right after the drives advanced, so a change recorded this tick strikes on the next drawn frame.
	InputDisplay->Tick();
	// Before the capture's tick, so a deadline that has passed ends the run on this tick rather than
	// after it has requested one more frame.
	TickAutoStop();
	CaptureBurstManager->Tick(DeltaTime);
	Screenshots->Tick();
	Stills->Tick();
	DrainWatchedTokens();
	return true;
}

void FPlayCheckModule::TickAutoStop()
{
	if (AutoStopToken == 0)
	{
		return;
	}
	const double NowSeconds = FPlatformTime::Seconds();
	// A run still discarding warm-up frames -- the first frames at a size its capture fixed, which a busy GPU can take
	// seconds to draw, or warmup_frames -- has filmed none of its seconds, so they are counted from the tick that sees its
	// first kept frame.
	const double WaitedSeconds = NowSeconds - AutoStopArmedAtSeconds;
	if (CaptureBurstManager->IsWarmingUp(AutoStopToken) && WaitedSeconds < MaxAutoStopWarmupWaitSeconds)
	{
		if (!bAutoStopWaitingForWarmup)
		{
			bAutoStopWaitingForWarmup = true;
			UE_LOGF(LogPlayCheck, Log,
				"auto-stop for token=%llu waits for the run's warm-up: its %.2fs are counted from its first kept frame (for at most %.0fs)",
				AutoStopToken, AutoStopSeconds, MaxAutoStopWarmupWaitSeconds);
		}
		return;
	}
	if (bAutoStopWaitingForWarmup)
	{
		// A warm-up that never ended (a viewport that draws nothing) ends the run now rather than after its seconds.
		bAutoStopWaitingForWarmup = false;
		const bool bWarmupEnded = WaitedSeconds < MaxAutoStopWarmupWaitSeconds;
		AutoStopDeadlineSeconds = bWarmupEnded ? NowSeconds + AutoStopSeconds : NowSeconds;
		UE_LOGF(LogPlayCheck, Log, "auto-stop for token=%llu: %ls %.2fs after it was armed, so the run ends in %.2fs",
			AutoStopToken, bWarmupEnded ? TEXT("the warm-up ended") : TEXT("gave up waiting for the warm-up"), WaitedSeconds,
			AutoStopDeadlineSeconds - NowSeconds);
	}
	if (NowSeconds < AutoStopDeadlineSeconds)
	{
		return;
	}

	const uint64 RunToken = AutoStopToken;
	const double LateBySeconds = NowSeconds - AutoStopDeadlineSeconds;
	AutoStopToken = 0;
	AutoStopDeadlineSeconds = 0.0;

	// The run may have been ended by hand, or torn down with its world, between arming and firing.
	// RequestEnd refuses a stale token rather than treating it as fatal, so this stays a log line.
	const bool bAccepted = CaptureBurstManager->RequestEnd(RunToken);
	UE_LOGF(LogPlayCheck, Log,
		"auto-stop fired for token=%llu accepted=%d (%.3fs after its deadline)", RunToken, bAccepted ? 1 : 0, LateBySeconds);
}

void FPlayCheckModule::DrainWatchedTokens()
{
	// One ready token at a time, searched afresh after each broadcast: a listener may tear down a world,
	// which drains again on this call stack, or watch a new token, so no index survives a broadcast.
	for (;;)
	{
		const int32 TokenIndex = WatchedTokens.IndexOfByPredicate(
			[this](const uint64 Candidate) { return CaptureBurstManager->HasResult(Candidate); });
		if (TokenIndex == INDEX_NONE)
		{
			return;
		}
		const uint64 RunToken = WatchedTokens[TokenIndex];

		FPlayCheckBurstResult Result;
		const bool bConsumed = CaptureBurstManager->TryConsumeResult(RunToken, Result);
		WatchedTokens.RemoveAt(TokenIndex);
		if (!ensureMsgf(bConsumed,
			TEXT("watched run token=%llu reported a result but would not yield it -- reporting it as failed"), RunToken))
		{
			BroadcastUndeliveredRun(RunToken, TEXT("result_unavailable"));
			continue;
		}

		UE_LOGF(LogPlayCheck, Log,
			"capture complete: tag=%ls success=%d frames=%d mp4_status=%ls dir=%ls",
			*Result.Tag, Result.bSuccess ? 1 : 0, Result.FrameCount, *Result.Mp4Status, *Result.OutputDirectory);

		CaptureCompletedDelegate.Broadcast(Result);
	}
}

void FPlayCheckModule::BroadcastUndeliveredRun(const uint64 RunToken, const TCHAR* const Reason)
{
	FPlayCheckBurstResult Result;
	Result.RunToken = RunToken;
	Result.bSuccess = false;
	Result.FailureReason = Reason;
	Result.Mp4Status = FString::Printf(TEXT("aborted:%s"), Reason);
	UE_LOGF(LogPlayCheck, Warning, "run token=%llu ended with no result to deliver (%ls) -- reporting it as failed",
		RunToken, Reason);
	CaptureCompletedDelegate.Broadcast(Result);
}

void FPlayCheckModule::OnWorldTickStart(UWorld* World, ELevelTick, float)
{
	check(World);
	// As OnTick: ShutdownModule removes this delegate before it resets the manager.
	check(DriveManager.IsValid());
	DriveManager->OnWorldTickStart(*World);
}

void FPlayCheckModule::OnWorldBeginTearDown(UWorld* World)
{
	check(World);
	// As OnTick: ShutdownModule removes this delegate before it resets either manager.
	check(DriveManager.IsValid() && CaptureBurstManager.IsValid() && RenderModes.IsValid() && InputDisplay.IsValid());
	DriveManager->OnWorldBeginTearDown(*World);
	InputDisplay->OnWorldBeginTearDown(*World);
	RenderModes->OnWorldBeginTearDown(*World);

	// OnWorldTeardown early-returns when idle, for a world the run does not film or slow,
	// for a run stamping its frames or encoding its mp4, and for a finished run, so this
	// costs nothing on the common path and is safe for the several worlds a PIE session tears down.
	const uint64 AbortedToken = CaptureBurstManager->OnWorldTeardown(World);
	if (AbortedToken == 0)
	{
		return;
	}

	if (AutoStopToken == AbortedToken)
	{
		AutoStopToken = 0;
		AutoStopDeadlineSeconds = 0.0;
	}

	// The abort set the run's failed result aside under its token. A watcher -- a script awaiting
	// this run -- is told now, through the same broadcast a finished run uses, rather than on a tick
	// that may never come; a self-polling owner (a Lua coroutine in mi.capture_end) collects it when
	// it next polls.
	UE_LOGF(LogPlayCheck, Warning, "capture token=%llu aborted by world teardown -- delivering it as failed",
		AbortedToken);
	DrainWatchedTokens();
}
