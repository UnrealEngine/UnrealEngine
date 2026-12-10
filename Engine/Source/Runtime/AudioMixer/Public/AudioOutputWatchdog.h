// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioMixer.h"
#include "Containers/ArrayView.h"
#include "Containers/MpscQueue.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

// Forward-declared (UENUM from AudioDeviceNotificationSubsystem.h, which pulls in Engine.h) to keep this header light; underlying type must match.
enum class EAudioDeviceChangedState : uint8;
class UAudioDeviceNotificationSubsystem;

namespace Audio
{
	class FMixerDevice;

	// Reason an audio device health event was reported; mirrored as a string analytics attribute so queries can filter without exploding event names.
	enum class EAudioDeviceHealthReason : uint8
	{
		// No render callback for longer than au.Telemetry.StallThresholdMs (driver hang, OS audio-service crash, render-thread deadlock).
		Stall,

		// Underrun counter rose past au.Telemetry.UnderrunThreshold/tick for au.Telemetry.StarveSustainMs, a real output-path fault, unlike a silent-but-intended buffer (mute, gain).
		Starved,

		// Rendered buffer contained non-finite samples (NaN/Inf): a corrupt mix/effect/source, not a device fault. Edge-triggered on onset.
		Corrupt,

		// Platform notified us the output endpoint went away (unplugged, removed, session lost).
		DeviceLost,

		// No FormatChanged reason on purpose: Windows-only producer, no cross-platform delegate, so it would be permanently empty; WASAPI already routes format changes through the device-swap path.

		// A swap parked on the null (silent) renderer: still "renders" but output goes nowhere. Reported only once stuck past au.Telemetry.NullRenderStuckMs so a brief pass-through doesn't.
		NullRenderFallback,

		// Edge-triggered event sent when a previously-reported bad state has recovered.
		Recovered,
	};

	struct FAudioDeviceHealthReport
	{
		EAudioDeviceHealthReason Reason = EAudioDeviceHealthReason::Stall;

		// Elapsed fault time (ms) from onset: Stall/Starved = detection latency; NullRenderFallback = time on null; Recovered = onset until cleared; Corrupt/DeviceLost = edge (0).
		double DurationMs = 0.0;

		// Platform device snapshot at time of report. AudioDeviceId is the raw platform endpoint id, obfuscated at the warehouse (Schema Registry), not here.
		FString PlatformApi;
		FString DeviceName;
		FString AudioDeviceId;
		int32   SampleRate     = 0;
		int32   NumChannels    = 0;

		// Informational context captured with every report (no longer used for detection).
		int32   ActiveSources  = 0;
		// Reserved schema placeholder, 0 until the peak/loudness heuristic lands (see OnRenderExit); kept in the schema now so downstream CSV/analytics need not migrate.
		float   LastBufferPeak = 0.0f;

		// Seconds since the audio engine initialized.
		double  SessionTimeSec = 0.0;

		// True for QA-generated reports so queries can exclude them: au.Telemetry.Simulate, DebugEmitReport, and organic reports produced while au.Telemetry.ForceUnderruns is running (not Simulate alone).
		bool    bIsSynthetic   = false;
	};

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnAudioDeviceHealthEvent, const FAudioDeviceHealthReport& /*Report*/);

	// Detects audio output failures from the mixer's perspective and reports via Audio::Analytics::RecordEvent_DeviceHealth and a public delegate. One per FMixerDevice; construct after the stream opens, destroy after it stops.
	class FAudioOutputWatchdog
	{
	public:
		FAudioOutputWatchdog(FMixerDevice* const InOwner);
		~FAudioOutputWatchdog();

		FAudioOutputWatchdog(const FAudioOutputWatchdog&) = delete;
		FAudioOutputWatchdog& operator=(const FAudioOutputWatchdog&) = delete;

		// Audio render thread. Scans OutputBuffer for non-finite samples to edge-detect corruption and refreshes the render heartbeat the stall detector consumes. No buffer peak here (see LastBufferPeak).
		void OnRenderExit(const TArrayView<const float> OutputBuffer);

		// Game thread. Called when the output device this mixer renders to goes away.
		void OnDeviceLost();

		// Any thread (audio thread at swap-complete, game thread at init). Hands the watchdog the device just swapped to. Lock-free: enqueues onto an MPSC queue the watchdog drains on the game thread (see UpdateDeviceSnapshot), so no state or lock lives on FMixerDevice.
		void NotifyDeviceSwap(const FAudioPlatformDeviceInfo& InInfo);

		// Mixer-context suspend/resume (FMixerDevice::SuspendContext/ResumeContext, audio or game thread). The state lives here, not on FMixerDevice. Resume bumps the counter only for a real suspend/resume pair (iOS calls ResumeContext on every activate without a matching suspend).
		void NotifyContextSuspended();
		void NotifyContextResumed();

	private:
		// Lazily attaches to UAudioDeviceNotificationSubsystem's native device-removed/unplugged delegates; called from Tick because the subsystem may not exist when the mixer first inits.
		void EnsureDeviceNotificationsSubscribed();
		void HandleDeviceRemovedNative(const FString DeviceId);
		void HandleDeviceStateChangedNative(const FString DeviceId, const EAudioDeviceChangedState NewState);

		// True when DeviceId names the output device this mixer is currently rendering to.
		bool IsOurRenderDevice(const FString& DeviceId) const;

		// Completed-swap record pushed by NotifyDeviceSwap (producer thread) and drained by the watchdog (game thread). Carries the new device's id/geometry plus the real swap time, stamped at enqueue.
		struct FDeferredDeviceInfo
		{
			FString DeviceId;
			int32   SampleRate = 0;
			int32   NumChannels = 0;
			bool    bIsSystemDefault = false;
			double  SwapTimeSec = 0.0;
		};

		// The watchdog's own current-device view. Game-thread-only, so no lock: refreshed from DeferredDeviceInfos by UpdateDeviceSnapshot before any read.
		struct FDeviceSnapshot
		{
			FString DeviceId;
			FString PreviousDeviceId;
			double  DeviceSwapTimeSec = 0.0;
			int32   SampleRate = 0;
			int32   NumChannels = 0;
			bool    bIsSystemDefault = false;
		};
		FDeviceSnapshot DeviceSnapshot;

		// Lock-free MPSC queue of completed swaps: producers are the audio/game thread (NotifyDeviceSwap), the single consumer is the watchdog on the game thread. Keeps all device state off FMixerDevice and avoids any lock (per review).
		TMpscQueue<FDeferredDeviceInfo> DeferredDeviceInfos;

		// Game thread. Drains DeferredDeviceInfos keeping only the latest entry (CL 59065614 pattern) and folds it into DeviceSnapshot, moving the prior id to previous on a change. Call before reading DeviceSnapshot.
		void UpdateDeviceSnapshot();

	public:

#if !UE_BUILD_SHIPPING
		// Schedules a synthetic report of the given reason on the next Tick. Non-Shipping; used by au.Telemetry.Simulate.
		void TriggerSimulatedReport(const EAudioDeviceHealthReason Reason);

		// Injects genuine underruns into the platform counter each tick for DurationSeconds so the live starvation pipeline runs for real. Used by au.Telemetry.ForceUnderruns.
		void TriggerForcedUnderruns(const double DurationSeconds);

		// Dumps detection state + real audio geometry to the log (au.Telemetry.DumpState); logs the DeviceId LENGTH only, never its value, to keep identity out of collected logs.
		void LogDiagnosticState() const;
#endif // !UE_BUILD_SHIPPING

		// Multicast delegate fired on every health report (organic or synthetic); game code subscribes to forward into its own analytics (e.g. FortAnalytics), and the CSV sink also attaches here.
		static AUDIOMIXER_API FOnAudioDeviceHealthEvent& OnHealthEvent();

		// Drops the ticker, delegates, registry entry and owner so the leaked watchdog does no more game-thread work (see FMixerDevice teardown). Does not protect a live render thread. Game thread only.
		void DetachForLeak();

#if !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS
		// Emits a fully-formed report through the shared sink path, bypassing thresholds and the cap, for tests with no live device. Guard is the UNION of both callers: a Shipping target can force WITH_DEV_AUTOMATION_TESTS on, so !UE_BUILD_SHIPPING alone would drop this symbol.
		static void DebugEmitReport(const EAudioDeviceHealthReason Reason, const bool bIsSynthetic);

		// Path of the CSV file this process's sink currently has open, or empty if none. Tests assert against this instead of scanning the shared output dir, which another process can win.
		static FString GetCsvSinkFilePathForTest();
#endif // !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS

	private:
		// FTSTicker callback. Returns true to stay registered.
		bool Tick(const float DeltaTime);

		// Full reset: detection inputs (underrun/corrupt baselines) AND the fault/null/device-loss latches. Never clears EventsThisSession. The suspend path calls CloseOpenEpisodesForSuspend first so a cut-short episode isn't left unpaired.
		void ResetTransientDetectionState();

		// Emits the paired Recovered for any open fault/null/device-loss episode before a suspend or resume-drain reset clears the latch, so a cut-short episode keeps its pairing. Mirrors Tick's device-loss-owns-the-close rule.
		void CloseOpenEpisodesForSuspend(const double Now);

		// App lifecycle: a backgrounded app stops render callbacks, which detectors would misread as a fault. Set atomics only and defer to Tick, safe whichever thread broadcasts.
		void HandleAppSuspend();
		void HandleAppResume();

		// Builds a snapshot from current device/session state.
		FAudioDeviceHealthReport MakeReport(const EAudioDeviceHealthReason Reason, const double DurationMs) const;

		// Fires the report through the analytics helper, the public delegate, and the log.
		void Report(const FAudioDeviceHealthReport& InReport);

		// Removes the ticker, lifecycle/device delegates, and active-watchdog entry. Called by the destructor; runs once.
		void UnregisterGameThreadCallbacks();

		// Owner back-pointer, set at construction and read on the render thread in OnRenderExit (atomic for that cross-thread read).
		std::atomic<FMixerDevice*> OwnerAtomic { nullptr };

		// True once the constructor registered the game-thread callbacks; gates UnregisterGameThreadCallbacks to run exactly once.
		bool bGameThreadCallbacksRegistered = false;

		// Render-thread → game-thread heartbeat. Wall-clock seconds.
		std::atomic<double> LastRenderExitSec  { 0.0 };
		std::atomic<int32>  ActiveSourcesAtLastRender { 0 };

		// Cumulative count of render callbacks that produced non-finite buffers; game thread diffs this to edge-detect corruption onset.
		std::atomic<int32>  NonFiniteRenderEvents { 0 };

		// Set by TriggerSimulatedReport, consumed by Tick. INDEX_NONE = nothing pending.
		std::atomic<int32>  PendingSimulatedReport { INDEX_NONE };

		// Game-thread-only state machine for sustained faults (stall, starvation).
		enum class EHealthState : uint8 { Healthy, Stalled, Starved };
		EHealthState CurrentState     = EHealthState::Healthy;
		double       StateEnteredAt   = 0.0;

		// Wall-clock onset of the current raw-fault episode, captured before sustain confirmation so durations are true elapsed fault time (stall: last good render; starvation: first starving tick). Valid only while in flight.
		double       FaultOnsetSec    = 0.0;
		bool         bFaultOnsetValid = false;

		// Which fault kind FaultOnsetSec belongs to; an episode that changes kind (starvation to stall) must re-capture the onset, since bFaultOnsetValid alone stays true across the change.
		EHealthState FaultOnsetKind   = EHealthState::Healthy;

		// Per-watchdog failure-report budget (Recovered is exempt). NOTE: per instance, not process-wide: it resets on device re-init and each mixer device on an endpoint keeps its own, so it is not a true process-wide cap (de-dup / process cap is a tracked follow-up).
		int32        EventsThisSession = 0;
		bool         bReportedCurrent = false;

		// Underrun-delta tracking (game thread): UnderrunCount is cumulative on the platform, so compare against the previous tick for underruns-per-tick.
		int32        LastUnderrunTotal = 0;
		bool         bUnderrunBaselineValid = false;

		// Corruption edge tracking (game thread). bCorruptReported latches so a continuously-corrupt stream reports once; re-arm requires a RUN of clean ticks, else an intermittent NaN source drains the session cap in ~20s.
		int32        LastNonFiniteTotal = 0;
		bool         bCorruptReported  = false;
		int32        CleanTicksSinceCorrupt = 0;

		// Null-render-fallback tracking (game thread): wall-clock when first observed on the null device (0 = not on it); edge guard so a stuck episode reports once.
		double       NullDeviceEnteredAt = 0.0;
		bool         bNullRenderReported = false;

		// Device-loss tracking (game thread). One physical loss raises BOTH DeviceRemoved and StateChanged(Unplugged) (and can re-notify mid-swap); bDeviceLostReported latches so they collapse to one report. Tick fires the paired Recovered after a short healthy settle.
		double       DeviceLostAt = 0.0;           // wall-clock of the reported loss (0 = not lost)
		bool         bDeviceLostReported = false;
		double       DeviceLostHealthySince = 0.0; // wall-clock the stream first looked healthy again (0 = not yet)

		// Real-underrun injection: wall-clock deadline until which Tick injects underruns into the platform counter. 0 = inactive. Non-shipping test affordance only.
		double       ForceUnderrunUntilSec = 0.0;

		// True while an injected-underrun episode is in flight, so its reports are tagged synthetic: ForceUnderruns runs the ORGANIC path, so otherwise its events would be indistinguishable from real starvation.
		bool         bForcedUnderrunEpisodeActive = false;

		double       SessionStartSec  = 0.0;

		// True between an app deactivate/background and the matching reactivate; detection is inert while set, and bAppResumePending hands the resume to the next Tick. Atomic as a cheap cross-platform guard (iOS marshals these to the game thread).
		std::atomic<bool> bAppSuspended    { false };
		std::atomic<bool> bAppResumePending{ false };

		// Mixer-context suspend state (iOS audio-session interruptions etc.), set from FMixerDevice::SuspendContext/ResumeContext via NotifyContext* on the audio/game thread, read by Tick. Atomic: no lock, and no state on FMixerDevice.
		std::atomic<bool>   bContextSuspended { false };
		std::atomic<uint32> ContextResumeCount { 0 };

		// Game-thread-only cache of ContextResumeCount; a change signals a mixer-context resume Tick must re-baseline, including one that completed between ticks.
		uint32 LastSeenContextResumeCount = 0;

		// FTSTicker handle for unregistration in dtor.
		FTSTicker::FDelegateHandle TickHandle;

		// UAudioDeviceNotificationSubsystem native-delegate subscription state. The weak pointer records the exact instance subscribed to, so teardown unbinds from it rather than re-fetching via the static getter (which may return null or a different instance).
		TWeakObjectPtr<UAudioDeviceNotificationSubsystem> DeviceNotificationSubsystem;
		bool            bDeviceNotificationsSubscribed = false;
		FDelegateHandle DeviceRemovedHandle;
		FDelegateHandle DeviceStateChangedHandle;

		// FCoreDelegates app-lifecycle subscriptions, unregistered in the dtor.
		FDelegateHandle AppWillDeactivateHandle;
		FDelegateHandle AppHasReactivatedHandle;
		FDelegateHandle AppWillEnterBackgroundHandle;
		FDelegateHandle AppHasEnteredForegroundHandle;
	};
}

// GLOBAL scope on purpose: a namespace-Audio overload would hide the global LexToString(bool) from unqualified calls in other Audio-module code (breaking Clang unity builds); still found via ADL.
AUDIOMIXER_API const TCHAR* LexToString(const Audio::EAudioDeviceHealthReason Reason);
