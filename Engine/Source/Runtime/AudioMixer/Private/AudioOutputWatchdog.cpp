// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioOutputWatchdog.h"

#include "AudioAnalytics.h"
#include "AudioDeviceNotificationSubsystem.h"
#include "AudioMixerDevice.h"
#include "AudioMixerDiagnosticState.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CString.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"

// Global scope (not namespace Audio, which would hide the global LexToString(bool)); stays compiled when analytics is off so the bridge still links.
const TCHAR* LexToString(const Audio::EAudioDeviceHealthReason Reason)
{
	switch (Reason)
	{
	case Audio::EAudioDeviceHealthReason::Stall:              return TEXT("Stall");
	case Audio::EAudioDeviceHealthReason::Starved:            return TEXT("Starved");
	case Audio::EAudioDeviceHealthReason::Corrupt:            return TEXT("Corrupt");
	case Audio::EAudioDeviceHealthReason::DeviceLost:         return TEXT("DeviceLost");
	case Audio::EAudioDeviceHealthReason::NullRenderFallback: return TEXT("NullRenderFallback");
	case Audio::EAudioDeviceHealthReason::Recovered:          return TEXT("Recovered");
	}
	return TEXT("Unknown");
}

#if UE_AUDIO_ENABLE_ANALYTICS

DEFINE_LOG_CATEGORY_STATIC(LogAudioDeviceHealth, Log, All);

namespace Audio
{
	namespace
	{
		// Ships off (0) on purpose; always constructed but inert while 0, so 0<->1 toggles live with no device re-init. Do NOT default to 1.
		static int32 GAudioTelemetryEnabled = 0;
		FAutoConsoleVariableRef CVarAudioTelemetryEnabled(
			TEXT("au.Telemetry.Enabled"),
			GAudioTelemetryEnabled,
			TEXT("If non-zero, the audio output watchdog reports device stall / loss events. ")
			TEXT("Defaults to 0 (off); enabled selectively in live via hotfix for a safe rollout."),
			ECVF_Default);

		// No hysteresis yet: a stream flapping this threshold emits Stall/Recovered pairs and can exhaust MaxEventsPerSession; forced-swap sites would be higher-signal before broad enable.
		static int32 GAudioTelemetryStallThresholdMs = 2000;
		FAutoConsoleVariableRef CVarAudioTelemetryStallThresholdMs(
			TEXT("au.Telemetry.StallThresholdMs"),
			GAudioTelemetryStallThresholdMs,
			TEXT("Milliseconds without a render callback before reporting Audio.DeviceHealth.Stall. ")
			TEXT("Default 2000 (2x the 1s watchdog tick); compare au.OverrunTimeoutMSec=5000, which is where ")
			TEXT("the engine itself declares the render thread hung and forces a device swap."),
			ECVF_Default);

		static int32 GAudioTelemetryUnderrunThreshold = 2;
		FAutoConsoleVariableRef CVarAudioTelemetryUnderrunThreshold(
			TEXT("au.Telemetry.UnderrunThreshold"),
			GAudioTelemetryUnderrunThreshold,
			TEXT("Number of new output-buffer underruns within a single watchdog tick (~1s) that counts as a starving tick."),
			ECVF_Default);

		static int32 GAudioTelemetryStarveSustainMs = 2000;
		FAutoConsoleVariableRef CVarAudioTelemetryStarveSustainMs(
			TEXT("au.Telemetry.StarveSustainMs"),
			GAudioTelemetryStarveSustainMs,
			TEXT("Milliseconds of sustained underrun starvation before reporting Audio.DeviceHealth.Starved."),
			ECVF_Default);

		static int32 GAudioTelemetryMaxEventsPerSession = 10;
		FAutoConsoleVariableRef CVarAudioTelemetryMaxEventsPerSession(
			TEXT("au.Telemetry.MaxEventsPerSession"),
			GAudioTelemetryMaxEventsPerSession,
			TEXT("Cap on device-health failure reports per watchdog instance (resets on device re-init; not de-duplicated across mixer devices). Prevents runaway spam."),
			ECVF_Default);

		// Writes raw device identity to disk outside the analytics governance path, so it must never ship reachable (cheat-gated, compiled out of retail).
#if !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS
		static int32 GAudioTelemetryCsvSink = 0;
		FAutoConsoleVariableRef CVarAudioTelemetryCsvSink(
			TEXT("au.Telemetry.CsvSink"),
			GAudioTelemetryCsvSink,
			TEXT("If non-zero, device-health reports are appended to a CSV under Saved/Audio/DeviceHealth/.\n")
			TEXT("Dev/test only (cheat-gated). Offline-verifiable sink for synthetic-event testing; no analytics backend required."),
			ECVF_Cheat);
#endif // !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS

		// Hand-synced mirror of WASAPI's NullRendererFallbackSeconds=5.0 (not referenceable cross-platform); the stuck window below is set past it so a normal swap through null doesn't fire.
		static constexpr int32 GNullRenderBackendFallbackMs = 5000;
		static int32 GAudioTelemetryNullRenderStuckMs = GNullRenderBackendFallbackMs + 1000;
		FAutoConsoleVariableRef CVarAudioTelemetryNullRenderStuckMs(
			TEXT("au.Telemetry.NullRenderStuckMs"),
			GAudioTelemetryNullRenderStuckMs,
			TEXT("Milliseconds the mixer must be continuously on the null (silent) renderer before ")
			TEXT("reporting Audio.DeviceHealth.NullRenderFallback. Defaults to the WASAPI backend's ")
			TEXT("null-render fallback window plus a recovery margin; see AudioOutputWatchdog.cpp."),
			ECVF_Default);

		// Floors for the hotfix-tunable thresholds above: a 0/negative value pushed live would fire on healthy hardware (fleet-wide fabricated fault). Each is the smallest value that can't fire on a healthy stream.
		static constexpr int32 GMinStallThresholdMs  = 100;
		static constexpr int32 GMinStarveSustainMs   = 1;
		static constexpr int32 GMinNullRenderStuckMs = GNullRenderBackendFallbackMs;

		// Clean ticks before the corruption edge re-arms; a single tick would let an intermittently-NaN source re-report every tick and drain MaxEventsPerSession.
		static constexpr int32 GCorruptRearmCleanTicks = 5;

		FOnAudioDeviceHealthEvent& GetHealthEventDelegate()
		{
			static FOnAudioDeviceHealthEvent Delegate;
			return Delegate;
		}

		// Active watchdog list (game-thread only); the console commands walk this.
		TArray<FAudioOutputWatchdog*>& GetActiveWatchdogs()
		{
			static TArray<FAudioOutputWatchdog*> List;
			return List;
		}

#if !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS
		FString CsvEscape(const FString& In)
		{
			FString Out = In;
			Out.ReplaceInline(TEXT("\""), TEXT("\"\""));
			return FString::Printf(TEXT("\"%s\""), *Out);
		}

		// Path of the CSV file the sink currently has open (this process), published for the automation tests so they assert against the sink's own file instead of "newest in a shared dir" (which another process can win). Empty when no file is open.
		static FString GDeviceHealthCsvFilePath;

		// Offline CSV sink for synthetic-event verification; no analytics backend needed.
		class FDeviceHealthCsvSink
		{
		public:
			FDeviceHealthCsvSink()
			{
				EventHandle = GetHealthEventDelegate().AddRaw(this, &FDeviceHealthCsvSink::OnEvent);
			}

			~FDeviceHealthCsvSink()
			{
				GetHealthEventDelegate().Remove(EventHandle);
				CloseFile();
			}

		private:
			void OnEvent(const FAudioDeviceHealthReport& R)
			{
				if (GAudioTelemetryCsvSink == 0)
				{
					return;
				}

				if (Archive == nullptr && !OpenFile())
				{
					return;
				}

				Archive->Logf(TEXT("%s,%s,%.1f,%s,%s,%s,%d,%d,%d,%.6f,%.3f,%d"),
					*FDateTime::UtcNow().ToIso8601(),
					LexToString(R.Reason),
					R.DurationMs,
					*CsvEscape(R.PlatformApi),
					*CsvEscape(R.DeviceName),
					*CsvEscape(R.AudioDeviceId),
					R.SampleRate,
					R.NumChannels,
					R.ActiveSources,
					R.LastBufferPeak,
					R.SessionTimeSec,
					R.bIsSynthetic ? 1 : 0);
				Archive->Flush();
			}

			bool OpenFile()
			{
				const FString Dir = FPaths::ProjectSavedDir() / TEXT("Audio") / TEXT("DeviceHealth");
				IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
				const FString FileName = Dir / FString::Printf(TEXT("DeviceHealth-%s.csv"), *FDateTime::UtcNow().ToString());
				Archive = IFileManager::Get().CreateFileWriter(*FileName, FILEWRITE_AllowRead);
				if (Archive == nullptr)
				{
					UE_LOGF(LogAudioDeviceHealth, Warning, "CSV sink failed to open '%ls'", *FileName);
					return false;
				}
				Archive->Logf(TEXT("TimestampUtc,Reason,DurationMs,PlatformApi,DeviceName,AudioDeviceId,SampleRate,NumChannels,ActiveSources,LastBufferPeak,SessionTimeSec,IsSynthetic"));
				Archive->Flush();
				GDeviceHealthCsvFilePath = FileName;
				UE_LOGF(LogAudioDeviceHealth, Display, "CSV sink writing to '%ls'", *FileName);
				return true;
			}

			void CloseFile()
			{
				if (Archive != nullptr)
				{
					Archive->Flush();
					Archive->Close();
					delete Archive;
					Archive = nullptr;
				}
				GDeviceHealthCsvFilePath.Reset();
			}

			FArchive* Archive = nullptr;
			FDelegateHandle EventHandle;
		};

		void EnsureCsvSinkExists()
		{
			static FDeviceHealthCsvSink Sink;
			(void)Sink;
		}
	}

	FString FAudioOutputWatchdog::GetCsvSinkFilePathForTest()
	{
		return GDeviceHealthCsvFilePath;
	}

	namespace
	{
#endif // !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS

		// Shared emission path for every report.
		void EmitHealthReport(const FAudioDeviceHealthReport& R)
		{
			UE_LOGF(LogAudioDeviceHealth, Warning,
				"Audio.DeviceHealth.%ls: DurationMs=%.1f Peak=%.6f Sources=%d Device='%ls' (%ls) %dHz %dch Synthetic=%d",
				LexToString(R.Reason), R.DurationMs, R.LastBufferPeak, R.ActiveSources,
				*R.DeviceName, *R.PlatformApi, R.SampleRate, R.NumChannels, R.bIsSynthetic ? 1 : 0);

			TArray<FAnalyticsEventAttribute> Attrs;
			Attrs.Emplace(TEXT("Reason"),         FString(LexToString(R.Reason)));
			Attrs.Emplace(TEXT("DurationMs"),     R.DurationMs);
			Attrs.Emplace(TEXT("PlatformApi"),    R.PlatformApi);
			Attrs.Emplace(TEXT("DeviceName"),     R.DeviceName);
			Attrs.Emplace(TEXT("AudioDeviceId"),  R.AudioDeviceId);
			Attrs.Emplace(TEXT("SampleRate"),     R.SampleRate);
			Attrs.Emplace(TEXT("NumChannels"),    R.NumChannels);
			Attrs.Emplace(TEXT("ActiveSources"),  R.ActiveSources);
			Attrs.Emplace(TEXT("LastBufferPeak"), R.LastBufferPeak);
			Attrs.Emplace(TEXT("SessionTimeSec"), R.SessionTimeSec);
			Attrs.Emplace(TEXT("IsSynthetic"),    R.bIsSynthetic);

			// Single "Audio.DeviceHealth" event; the reason rides in the "Reason" attribute above. The engine analytics
			// send is skipped during automation so test runs don't post fake faults here. The delegate still broadcasts
			// (the tests rely on it), so delegate subscribers such as the FortAnalytics bridge must themselves drop
			// synthetic or automation events.
			if (!GIsAutomationTesting)
			{
				Analytics::RecordEvent_DeviceHealth(Attrs);
			}
			GetHealthEventDelegate().Broadcast(R);
		}

		bool ParseSimulatedReason(const FString& In, EAudioDeviceHealthReason& Out)
		{
			if (In.Equals(TEXT("Stall"),         ESearchCase::IgnoreCase)) { Out = EAudioDeviceHealthReason::Stall;         return true; }
			if (In.Equals(TEXT("Starved"),       ESearchCase::IgnoreCase)) { Out = EAudioDeviceHealthReason::Starved;       return true; }
			if (In.Equals(TEXT("Corrupt"),       ESearchCase::IgnoreCase)) { Out = EAudioDeviceHealthReason::Corrupt;       return true; }
			if (In.Equals(TEXT("DeviceLost"),         ESearchCase::IgnoreCase)) { Out = EAudioDeviceHealthReason::DeviceLost;         return true; }
			if (In.Equals(TEXT("NullRenderFallback"), ESearchCase::IgnoreCase)) { Out = EAudioDeviceHealthReason::NullRenderFallback; return true; }
			return false;
		}

#if !UE_BUILD_SHIPPING
		FAutoConsoleCommand CCmdAudioTelemetrySimulate(
			TEXT("au.Telemetry.Simulate"),
			TEXT("Synthesize an audio device health event for offline test verification.\n")
			TEXT("Usage: au.Telemetry.Simulate <Stall|Starved|Corrupt|DeviceLost|NullRenderFallback>"),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				if (Args.Num() < 1)
				{
					UE_LOGF(LogAudioDeviceHealth, Display, "au.Telemetry.Simulate requires one argument: Stall|Starved|Corrupt|DeviceLost|NullRenderFallback");
					return;
				}

				EAudioDeviceHealthReason Reason;
				if (!ParseSimulatedReason(Args[0], Reason))
				{
					UE_LOGF(LogAudioDeviceHealth, Display, "Unknown reason '%ls'. Expected: Stall|Starved|Corrupt|DeviceLost|NullRenderFallback", *Args[0]);
					return;
				}

				// Refuse rather than silently no-op: with telemetry off, Tick drains the pending report, so QA would see "scheduled" but no event.
				if (GAudioTelemetryEnabled == 0)
				{
					UE_LOGF(LogAudioDeviceHealth, Error,
						"au.Telemetry.Simulate: telemetry is DISABLED (au.Telemetry.Enabled=0), so no event would be emitted. "
						"Run 'au.Telemetry.Enabled 1' first.");
					return;
				}

				// Prefer a live watchdog for the real device snapshot; fall back to device-less pre-init.
				TArray<FAudioOutputWatchdog*>& Active = GetActiveWatchdogs();
				if (Active.Num() > 0)
				{
					for (FAudioOutputWatchdog* Watchdog : Active)
					{
						Watchdog->TriggerSimulatedReport(Reason);
					}
					UE_LOGF(LogAudioDeviceHealth, Display, "au.Telemetry.Simulate: scheduled '%ls' on %d watchdog(s)", LexToString(Reason), Active.Num());
				}
				else
				{
					UE_LOGF(LogAudioDeviceHealth, Warning, "au.Telemetry.Simulate: no active watchdog; emitting device-less synthetic report for '%ls'", LexToString(Reason));
					FAudioOutputWatchdog::DebugEmitReport(Reason, /*bIsSynthetic*/ true);
				}
			}),
			ECVF_Default);

		FAutoConsoleCommand CCmdAudioTelemetryDumpState(
			TEXT("au.Telemetry.DumpState"),
			TEXT("Log the audio device-health detection state and the platform's real audio geometry.\n")
			TEXT("Works regardless of au.Telemetry.Enabled, so it can also be used to VERIFY inertness.\n")
			TEXT("Platform bring-up: run twice under load and compare UnderrunCount to prove the backend\n")
			TEXT("counts underruns organically; read CallbackBufferFrameSize for the real scan cost; check\n")
			TEXT("NullDeviceActive during a forced device swap to see if the null path exists at all."),
			FConsoleCommandDelegate::CreateLambda([]
			{
				TArray<FAudioOutputWatchdog*>& Active = GetActiveWatchdogs();
				if (Active.Num() == 0)
				{
					UE_LOGF(LogAudioDeviceHealth, Warning,
						"au.Telemetry.DumpState: no active watchdog. On a client this means the audio mixer is not "
						"initialized (or this is a dedicated server / -nosound run).");
					return;
				}

				UE_LOGF(LogAudioDeviceHealth, Display, "==== au.Telemetry.DumpState: %d active watchdog(s) ====", Active.Num());
				for (int32 Index = 0; Index < Active.Num(); ++Index)
				{
					UE_LOGF(LogAudioDeviceHealth, Display, "-- watchdog %d of %d --", Index + 1, Active.Num());
					if (Active[Index])
					{
						Active[Index]->LogDiagnosticState();
					}
				}
				UE_LOGF(LogAudioDeviceHealth, Display, "==== end au.Telemetry.DumpState ====");
			}),
			ECVF_Default);

		FAutoConsoleCommand CCmdAudioTelemetryForceUnderruns(
			TEXT("au.Telemetry.ForceUnderruns"),
			TEXT("Inject genuine output-buffer underruns for N seconds, exercising the live starvation path\n")
			TEXT("end to end (platform counter -> accessor -> per-tick delta -> sustain -> organic Starved).\n")
			TEXT("Unlike 'au.Telemetry.Simulate Starved' (which bypasses detection), this drives the real pipeline.\n")
			TEXT("Usage: au.Telemetry.ForceUnderruns [Seconds]  (default: enough to cross au.Telemetry.StarveSustainMs)"),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				// Refuse rather than silently no-op (see au.Telemetry.Simulate): with telemetry off, Tick clears the injection every tick.
				if (GAudioTelemetryEnabled == 0)
				{
					UE_LOGF(LogAudioDeviceHealth, Error,
						"au.Telemetry.ForceUnderruns: telemetry is DISABLED (au.Telemetry.Enabled=0), so no underruns would be injected. "
						"Run 'au.Telemetry.Enabled 1' first.");
					return;
				}

				// Minimum to RELIABLY cross the sustain: the window must cover the sustain PLUS the ~1s onset delay (1 Hz ticker) and land a sustained tick before it closes. The bare sustain is not enough.
				const double StarveSustainSec = FMath::Max(GAudioTelemetryStarveSustainMs, GMinStarveSustainMs) / 1000.0;
				const double TickSlackSeconds = 2.0;
				const double MinUsefulSeconds = StarveSustainSec + TickSlackSeconds;
				double Seconds = MinUsefulSeconds + 1.0;
				if (Args.Num() >= 1)
				{
					// Atod returns 0.0 for non-numeric input (no error), reject anything that can't cross the sustain threshold.
					const double Parsed = FCString::Atod(*Args[0]);
					if (Parsed <= 0.0)
					{
						UE_LOGF(LogAudioDeviceHealth, Error,
							"au.Telemetry.ForceUnderruns: '%ls' is not a positive number of seconds.", *Args[0]);
						return;
					}
					if (Parsed < MinUsefulSeconds)
					{
						UE_LOGF(LogAudioDeviceHealth, Error,
							"au.Telemetry.ForceUnderruns: %.1fs is too short; Starved needs au.Telemetry.StarveSustainMs (%.1fs) plus ~%.1fs of ticker slack. "
							"Pass at least %.1fs.", Parsed, StarveSustainSec, TickSlackSeconds, MinUsefulSeconds);
						return;
					}
					Seconds = Parsed;
				}

				TArray<FAudioOutputWatchdog*>& Active = GetActiveWatchdogs();
				if (Active.Num() == 0)
				{
					UE_LOGF(LogAudioDeviceHealth, Warning, "au.Telemetry.ForceUnderruns: no active watchdog; is the audio mixer initialized?");
					return;
				}

				for (FAudioOutputWatchdog* Watchdog : Active)
				{
					Watchdog->TriggerForcedUnderruns(Seconds);
				}
				UE_LOGF(LogAudioDeviceHealth, Display,
					"au.Telemetry.ForceUnderruns: injecting underruns for %.1fs across %d watchdog(s); expect Audio.DeviceHealth.Starved (IsSynthetic=1) after ~%.1fs.",
					Seconds, Active.Num(), MinUsefulSeconds);
			}),
			ECVF_Default);
#endif // !UE_BUILD_SHIPPING
	}

	FAudioOutputWatchdog::FAudioOutputWatchdog(FMixerDevice* const InOwner)
		: OwnerAtomic(InOwner)
	{
		check(IsInGameThread());
		check(InOwner);

		// Seed the device snapshot from the current device (safe to read here: InitializeHardware has opened the stream but not started the render thread, so no swap is in flight). Later swaps arrive via NotifyDeviceSwap.
		const FAudioPlatformDeviceInfo& InitialInfo = InOwner->GetPlatformDeviceInfo();
		DeviceSnapshot.DeviceId         = InitialInfo.DeviceId;
		DeviceSnapshot.SampleRate       = InitialInfo.SampleRate;
		DeviceSnapshot.NumChannels      = InitialInfo.NumChannels;
		DeviceSnapshot.bIsSystemDefault = InitialInfo.bIsSystemDefault;

		const double Now = FPlatformTime::Seconds();
		SessionStartSec = Now;
		LastRenderExitSec.store(Now, std::memory_order_relaxed);

#if !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS
		EnsureCsvSinkExists();
#endif // !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS

		TickHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FAudioOutputWatchdog::Tick),
			1.0f /* one second */);

		// Backend stops callbacks while backgrounded (iOS deactivate/reactivate, Android background/foreground), which the stall detector would misread as a fault; inert on Windows, which never suspends.
		AppWillDeactivateHandle       = FCoreDelegates::ApplicationWillDeactivateDelegate.AddRaw(this, &FAudioOutputWatchdog::HandleAppSuspend);
		AppHasReactivatedHandle       = FCoreDelegates::ApplicationHasReactivatedDelegate.AddRaw(this, &FAudioOutputWatchdog::HandleAppResume);
		AppWillEnterBackgroundHandle  = FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddRaw(this, &FAudioOutputWatchdog::HandleAppSuspend);
		AppHasEnteredForegroundHandle = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddRaw(this, &FAudioOutputWatchdog::HandleAppResume);

		GetActiveWatchdogs().AddUnique(this);
		bGameThreadCallbacksRegistered = true;
	}

	FAudioOutputWatchdog::~FAudioOutputWatchdog()
	{
		UnregisterGameThreadCallbacks();
	}

	void FAudioOutputWatchdog::UnregisterGameThreadCallbacks()
	{
		check(IsInGameThread());
		if (!bGameThreadCallbacksRegistered)
		{
			return;
		}
		bGameThreadCallbacksRegistered = false;

		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);

		// On iOS these lifecycle delegates are marshaled to the game thread (FFunctionGraphTask / FAppleAsyncTask), so this Remove serializes with any broadcast; no concurrent Broadcast+Remove race.
		FCoreDelegates::ApplicationWillDeactivateDelegate.Remove(AppWillDeactivateHandle);
		FCoreDelegates::ApplicationHasReactivatedDelegate.Remove(AppHasReactivatedHandle);
		FCoreDelegates::ApplicationWillEnterBackgroundDelegate.Remove(AppWillEnterBackgroundHandle);
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(AppHasEnteredForegroundHandle);

		if (bDeviceNotificationsSubscribed)
		{
			if (UAudioDeviceNotificationSubsystem* Sub = DeviceNotificationSubsystem.Get())
			{
				Sub->DeviceRemovedNative.Remove(DeviceRemovedHandle);
				Sub->DeviceStateChangedNative.Remove(DeviceStateChangedHandle);
			}
			DeviceNotificationSubsystem.Reset();
			bDeviceNotificationsSubscribed = false;
		}

		GetActiveWatchdogs().Remove(this);
	}

	void FAudioOutputWatchdog::DetachForLeak()
	{
		check(IsInGameThread());
		// Drops the ticker, delegates, registry entry and owner so the leaked watchdog does no more GAME-THREAD work (its ticker can't deref the freed device). It does NOT make a live render thread safe: a render thread still running during device destruction already use-after-frees the device (OnProcessAudioStream reads the slot, OnRenderExit derefs Owner). That is the engine's pre-existing invariant, which TeardownHardware/StopAudioStream satisfies by joining the render thread first; the call-site ensure flags the violation.
		UnregisterGameThreadCallbacks();
		OwnerAtomic.store(nullptr, std::memory_order_release);
	}

	void FAudioOutputWatchdog::OnRenderExit(const TArrayView<const float> OutputBuffer)
	{
		// Keep the heartbeat warm but skip the per-callback NaN scan, so telemetry-off clients pay almost nothing and a later hotfix-enable won't see a stale timestamp.
		if (GAudioTelemetryEnabled == 0)
		{
			LastRenderExitSec.store(FPlatformTime::Seconds(), std::memory_order_relaxed);
			return;
		}

		// Single pass to edge-detect corruption; bail on the first non-finite (NaN/Inf) sample. No buffer-peak scan (LastBufferPeak is a deferred schema placeholder, emitted as 0).
		bool bHasNonFinite = false;
		for (const float Sample : OutputBuffer)
		{
			if (!FMath::IsFinite(Sample))
			{
				bHasNonFinite = true;
				break;
			}
		}

		if (bHasNonFinite)
		{
			NonFiniteRenderEvents.fetch_add(1, std::memory_order_relaxed);
		}

		const FMixerDevice* const Owner = OwnerAtomic.load(std::memory_order_acquire);
		ActiveSourcesAtLastRender.store(Owner ? Owner->GetNumActiveSources() : 0, std::memory_order_relaxed);

		// Release on the LAST heartbeat store (paired with Tick's acquire) so the game thread sees a coherent snapshot, not a fresh timestamp beside a stale source/non-finite count.
		LastRenderExitSec.store(FPlatformTime::Seconds(), std::memory_order_release);
	}

	void FAudioOutputWatchdog::OnDeviceLost()
	{
		check(IsInGameThread());
		if (GAudioTelemetryEnabled == 0)
		{
			return;
		}
		// Latch: one physical loss raises both DeviceRemoved and StateChanged(Unplugged) and can re-notify mid-swap; report the edge once and let Tick fire the paired Recovered.
		if (bDeviceLostReported)
		{
			return;
		}
		// Cap the loss edge too (this bypasses the Tick cap check); Recovered stays exempt.
		if (EventsThisSession >= GAudioTelemetryMaxEventsPerSession)
		{
			return;
		}
		DeviceLostAt = FPlatformTime::Seconds();
		DeviceLostHealthySince = 0.0;
		bDeviceLostReported = true;

		// Edge event, not a sustained state: 0 duration (per the FAudioDeviceHealthReport contract).
		Report(MakeReport(EAudioDeviceHealthReason::DeviceLost, 0.0));
	}

#if !UE_BUILD_SHIPPING
	void FAudioOutputWatchdog::TriggerSimulatedReport(const EAudioDeviceHealthReason Reason)
	{
		PendingSimulatedReport.store(static_cast<int32>(Reason), std::memory_order_release);
	}

	void FAudioOutputWatchdog::TriggerForcedUnderruns(const double DurationSeconds)
	{
		check(IsInGameThread());
		ForceUnderrunUntilSec = FPlatformTime::Seconds() + FMath::Max(DurationSeconds, 0.0);

		// Tag the driven episode synthetic: injection runs the ORGANIC pipeline, so otherwise its Starved/Recovered would contaminate the headline metric from QA.
		bForcedUnderrunEpisodeActive = true;
	}

	void FAudioOutputWatchdog::LogDiagnosticState() const
	{
		check(IsInGameThread());

		const double Now           = FPlatformTime::Seconds();
		const double LastExitSec   = LastRenderExitSec.load(std::memory_order_acquire);
		const double SinceRenderMs = (Now - LastExitSec) * 1000.0;

		// Report EFFECTIVE (post-floor) thresholds, not raw CVars: the floors are what correct a bad hotfix, so QA needs what the code actually used.
		const int32 EffStallMs     = FMath::Max(GAudioTelemetryStallThresholdMs,  GMinStallThresholdMs);
		const int32 EffStarveMs    = FMath::Max(GAudioTelemetryStarveSustainMs,   GMinStarveSustainMs);
		const int32 EffNullMs      = FMath::Max(GAudioTelemetryNullRenderStuckMs, GMinNullRenderStuckMs);
		const int32 EffUnderrunThr = FMath::Max(GAudioTelemetryUnderrunThreshold, 1);

		const TCHAR* StateStr =
			  (CurrentState == EHealthState::Stalled) ? TEXT("Stalled")
			: (CurrentState == EHealthState::Starved) ? TEXT("Starved")
			                                          : TEXT("Healthy");

		UE_LOGF(LogAudioDeviceHealth, Display,
			"  Enabled=%d AppSuspended=%d SessionElapsed=%.1fs Events=%d/%d (cap counts failures only; Recovered is exempt)",
			GAudioTelemetryEnabled,
			bAppSuspended.load(std::memory_order_acquire) ? 1 : 0,
			Now - SessionStartSec,
			EventsThisSession,
			GAudioTelemetryMaxEventsPerSession);

		UE_LOGF(LogAudioDeviceHealth, Display,
			"  Effective thresholds: Stall=%dms Starve=%dms@%d/tick NullRenderStuck=%dms CorruptRearm=%dticks",
			EffStallMs, EffStarveMs, EffUnderrunThr, EffNullMs, GCorruptRearmCleanTicks);

		UE_LOGF(LogAudioDeviceHealth, Display,
			"  Detection: State=%ls Reported=%d SinceLastRender=%.1fms OnsetValid=%d",
			StateStr, bReportedCurrent ? 1 : 0, SinceRenderMs, bFaultOnsetValid ? 1 : 0);

		UE_LOGF(LogAudioDeviceHealth, Display,
			"  Latches: NullRenderReported=%d DeviceLostReported=%d CorruptReported=%d CleanTicksSinceCorrupt=%d",
			bNullRenderReported ? 1 : 0, bDeviceLostReported ? 1 : 0,
			bCorruptReported ? 1 : 0, CleanTicksSinceCorrupt);

		UE_LOGF(LogAudioDeviceHealth, Display,
			"  Counters: NonFiniteRenderEvents=%d LastUnderrunTotal=%d BaselineValid=%d",
			NonFiniteRenderEvents.load(std::memory_order_relaxed),
			LastUnderrunTotal,
			bUnderrunBaselineValid ? 1 : 0);

		const FMixerDevice* const Owner = OwnerAtomic.load(std::memory_order_acquire);
		IAudioMixerPlatformInterface* Platform = Owner ? Owner->GetAudioMixerPlatform() : nullptr;
		if (!Platform)
		{
			UE_LOGF(LogAudioDeviceHealth, Warning, "  Platform: <none> (mixer not initialized)");
			return;
		}

		// Device id/geometry from the watchdog's own snapshot (refreshed each Tick from the lock-free swap queue; see UpdateDeviceSnapshot).
		const FDeviceSnapshot& Info = DeviceSnapshot;
		const FAudioPlatformSettings Settings = Platform->GetPlatformSettings();
		const FString Api = Platform->GetPlatformApi();

		// DeviceId LENGTH only, never the value (the raw endpoint id is identifying; see EGPI work); len 0 also means device-loss matching can't work here.
		UE_LOGF(LogAudioDeviceHealth, Display,
			"  Platform: Api='%ls' %dHz %dch NullDeviceActive=%d DeviceIdLen=%d SystemDefault=%d",
			*Api, Info.SampleRate, Info.NumChannels,
			Platform->IsUsingNullDevice() ? 1 : 0,
			Info.DeviceId.Len(),
			Info.bIsSystemDefault ? 1 : 0);

		// Buffer geometry drives the per-callback scan cost; CallbackBufferFrameSize is configured only for Windows (240) and iOS (1152), others adjust at runtime, so read it live.
		const int32 EffSampleRate = (Info.SampleRate > 0) ? Info.SampleRate : Settings.SampleRate;
		const double CallbackMs   = (EffSampleRate > 0)
			? (double)Settings.CallbackBufferFrameSize * 1000.0 / (double)EffSampleRate
			: 0.0;
		const double CallbacksPerSec = (CallbackMs > 0.0) ? (1000.0 / CallbackMs) : 0.0;
		const int32  FloatsPerCallback = Settings.CallbackBufferFrameSize * FMath::Max(Info.NumChannels, 1);

		UE_LOGF(LogAudioDeviceHealth, Display,
			"  Geometry: CallbackBufferFrameSize=%d NumBuffers=%d -> %.2fms/callback, %.0f callbacks/s, %d floats scanned per callback while enabled (%.0f floats/s)",
			Settings.CallbackBufferFrameSize, Settings.NumBuffers,
			CallbackMs, CallbacksPerSec, FloatsPerCallback, CallbacksPerSec * (double)FloatsPerCallback);

		// Call twice under load: a RISING lifetime total is the only proof this backend counts underruns organically (so Starved can fire); ForceUnderruns doesn't prove it.
		UE_LOGF(LogAudioDeviceHealth, Display,
			"  UnderrunCount(lifetime)=%d  <- call twice under load; rising == this backend counts underruns organically",
			Platform->GetDiagnosticState().GetNumOutputBufferUnderruns());
	}
#endif // !UE_BUILD_SHIPPING

	FOnAudioDeviceHealthEvent& FAudioOutputWatchdog::OnHealthEvent()
	{
		return GetHealthEventDelegate();
	}

// Guard is the UNION of both callers (see header): a Shipping target can force automation tests on, so !UE_BUILD_SHIPPING alone would drop this symbol the test needs.
#if !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS
	void FAudioOutputWatchdog::DebugEmitReport(const EAudioDeviceHealthReason Reason, const bool bIsSynthetic)
	{
		EnsureCsvSinkExists();

		FAudioDeviceHealthReport R;
		R.Reason       = Reason;
		R.bIsSynthetic = bIsSynthetic;
		R.PlatformApi  = TEXT("Test");
		R.DeviceName   = TEXT("(synthetic)");
		EmitHealthReport(R);
	}
#endif // !UE_BUILD_SHIPPING || WITH_DEV_AUTOMATION_TESTS

	bool FAudioOutputWatchdog::IsOurRenderDevice(const FString& DeviceId) const
	{
		// Notifications land on the game thread via AsyncTask, possibly after a swap already moved us off the lost device, so match the current id OR the just-replaced previous id within a short window. An empty id (PS5 system default) can't match; defer to the stall detector. DeviceSnapshot is refreshed each Tick (see UpdateDeviceSnapshot); a notification arriving before the next drain still matches the current id, which is correct.
		static constexpr double GDeviceLostSwapMatchWindowSec = 10.0;
		const FDeviceSnapshot& Snapshot = DeviceSnapshot;

		if (!Snapshot.DeviceId.IsEmpty() && Snapshot.DeviceId.Equals(DeviceId, ESearchCase::IgnoreCase))
		{
			return true;
		}

		const double Now = FPlatformTime::Seconds();
		return !Snapshot.PreviousDeviceId.IsEmpty()
			&& Snapshot.PreviousDeviceId.Equals(DeviceId, ESearchCase::IgnoreCase)
			&& (Now - Snapshot.DeviceSwapTimeSec) <= GDeviceLostSwapMatchWindowSec;
	}

	void FAudioOutputWatchdog::NotifyDeviceSwap(const FAudioPlatformDeviceInfo& InInfo)
	{
		// Producer side (audio thread at swap complete). Stamp the real swap time and enqueue; the watchdog folds it into DeviceSnapshot on the game thread (UpdateDeviceSnapshot). Lock-free, no state on FMixerDevice.
		FDeferredDeviceInfo Record;
		Record.DeviceId         = InInfo.DeviceId;
		Record.SampleRate       = InInfo.SampleRate;
		Record.NumChannels      = InInfo.NumChannels;
		Record.bIsSystemDefault = InInfo.bIsSystemDefault;
		Record.SwapTimeSec      = FPlatformTime::Seconds();
		DeferredDeviceInfos.Enqueue(MoveTemp(Record));
	}

	void FAudioOutputWatchdog::NotifyContextSuspended()
	{
		bContextSuspended.store(true, std::memory_order_release);
	}

	void FAudioOutputWatchdog::NotifyContextResumed()
	{
		// Bump the resume counter only for a real suspend/resume pair: iOS calls ResumeContext on every activate with no matching SuspendContext, and an unconditional bump would make Tick reset live detection on resumes that never suspended.
		if (bContextSuspended.exchange(false, std::memory_order_acq_rel))
		{
			ContextResumeCount.fetch_add(1, std::memory_order_release);
		}
	}

	void FAudioOutputWatchdog::UpdateDeviceSnapshot()
	{
		check(IsInGameThread());
		// Drain keeping only the latest (CL 59065614 pattern): rapid intermediate swaps collapse to the final device.
		TOptional<FDeferredDeviceInfo> Latest;
		for (TOptional<FDeferredDeviceInfo> Rec = DeferredDeviceInfos.Dequeue(); Rec.IsSet(); Rec = DeferredDeviceInfos.Dequeue())
		{
			Latest = MoveTemp(Rec);
		}
		if (!Latest.IsSet())
		{
			return;
		}
		const FDeferredDeviceInfo& New = Latest.GetValue();
		if (New.DeviceId != DeviceSnapshot.DeviceId)
		{
			DeviceSnapshot.PreviousDeviceId  = DeviceSnapshot.DeviceId;
			DeviceSnapshot.DeviceSwapTimeSec = New.SwapTimeSec;
		}
		DeviceSnapshot.DeviceId         = New.DeviceId;
		DeviceSnapshot.SampleRate       = New.SampleRate;
		DeviceSnapshot.NumChannels      = New.NumChannels;
		DeviceSnapshot.bIsSystemDefault = New.bIsSystemDefault;
	}

	void FAudioOutputWatchdog::EnsureDeviceNotificationsSubscribed()
	{
		if (bDeviceNotificationsSubscribed)
		{
			return;
		}
		UAudioDeviceNotificationSubsystem* Sub = UAudioDeviceNotificationSubsystem::Get();
		if (!Sub)
		{
			return; // subsystem not up yet; try again next tick
		}
		DeviceRemovedHandle      = Sub->DeviceRemovedNative.AddRaw(this, &FAudioOutputWatchdog::HandleDeviceRemovedNative);
		DeviceStateChangedHandle = Sub->DeviceStateChangedNative.AddRaw(this, &FAudioOutputWatchdog::HandleDeviceStateChangedNative);
		DeviceNotificationSubsystem = Sub;
		bDeviceNotificationsSubscribed = true;
	}

	void FAudioOutputWatchdog::HandleDeviceRemovedNative(const FString DeviceId)
	{
		// Inert when off: do no work (not even IsOurRenderDevice) after a 1->0 hotfix. OnDeviceLost re-checks too, since it's public.
		if (GAudioTelemetryEnabled == 0)
		{
			return;
		}
		if (IsOurRenderDevice(DeviceId))
		{
			OnDeviceLost();
		}
	}

	void FAudioOutputWatchdog::HandleDeviceStateChangedNative(const FString DeviceId, const EAudioDeviceChangedState NewState)
	{
		// Inert when off: do no work before IsOurRenderDevice after a 1->0 hotfix.
		if (GAudioTelemetryEnabled == 0)
		{
			return;
		}
		// Match the states the WASAPI backend treats as "device unavailable" (see FAudioMixerWasapi::OnDeviceStateChanged); omitting Disabled missed endpoint-disable swaps.
		const bool bDeviceUnavailable =
			   NewState == EAudioDeviceChangedState::Disabled
			|| NewState == EAudioDeviceChangedState::NotPresent
			|| NewState == EAudioDeviceChangedState::Unplugged;

		if (bDeviceUnavailable && IsOurRenderDevice(DeviceId))
		{
			OnDeviceLost();
		}
	}

	bool FAudioOutputWatchdog::Tick(const float DeltaTime)
	{
		// Fold any queued device swaps into the snapshot every tick (also bounds the lock-free queue, which producers push to even while telemetry is off).
		UpdateDeviceSnapshot();

		// Killswitch checked first so a disabled watchdog is fully inert yet resumes live next tick: drop any queued Simulate and clear transient accumulators (heartbeat stays warm via OnRenderExit).
		if (GAudioTelemetryEnabled == 0)
		{
			PendingSimulatedReport.store(INDEX_NONE, std::memory_order_relaxed);
			ResetTransientDetectionState();
			return true;
		}

		const FMixerDevice* const Owner = OwnerAtomic.load(std::memory_order_acquire);

		// Effective (floored) thresholds; see GMin* for why these are not all floored at 1.
		const int32 EffectiveStallThresholdMs  = FMath::Max(GAudioTelemetryStallThresholdMs,  GMinStallThresholdMs);
		const int32 EffectiveStarveSustainMs   = FMath::Max(GAudioTelemetryStarveSustainMs,   GMinStarveSustainMs);
		const int32 EffectiveNullRenderStuckMs = FMath::Max(GAudioTelemetryNullRenderStuckMs, GMinNullRenderStuckMs);

		// One clock read for the whole tick so the suspend gate and the stall math agree; a split read could let a real suspension still emit one Stall. SuspendGateExitSec is the pre-drain heartbeat; the stall math reloads it after the resume drain, which may re-baseline it.
		const double Now                = FPlatformTime::Seconds();
		const double SuspendGateExitSec = LastRenderExitSec.load(std::memory_order_acquire);

		// Context-suspend is trusted only once the heartbeat confirms callbacks actually stopped: iOS no-ops SuspendContext under background audio, leaving the flag true while rendering continues. Gating on the stall threshold suppresses a genuine interruption just as it would otherwise fire a Stall, while live audio keeps normal detection.
		const bool bContextSuspendedAndQuiet = bContextSuspended.load(std::memory_order_acquire) && (Now - SuspendGateExitSec) * 1000.0 > (double)EffectiveStallThresholdMs;

		// Suspend from either source: app lifecycle (deactivate/background, authoritative) or a mixer-context interruption confirmed quiet above. Close any open episode once, then stay inert until a resume re-baselines.
		if (bAppSuspended.load(std::memory_order_acquire) || bContextSuspendedAndQuiet)
		{
			PendingSimulatedReport.store(INDEX_NONE, std::memory_order_relaxed);
			CloseOpenEpisodesForSuspend(Now);
			ResetTransientDetectionState();
			return true;
		}

		// Drain a pending resume (app lifecycle, or a mixer-context resume whose counter moved, which also catches a suspend+resume between two ticks). Close any still-open episode BEFORE resetting so it keeps its paired Recovered, then re-baseline the heartbeat so the gap isn't read as a stall.
		const uint32 CurrentContextResumeCount = ContextResumeCount.load(std::memory_order_acquire);
		const bool   bContextResumed           = CurrentContextResumeCount != LastSeenContextResumeCount;
		LastSeenContextResumeCount             = CurrentContextResumeCount;
		if (bAppResumePending.exchange(false, std::memory_order_acquire) || bContextResumed)
		{
			CloseOpenEpisodesForSuspend(Now);
			LastRenderExitSec.store(Now, std::memory_order_release);
			ResetTransientDetectionState();
		}

		EnsureDeviceNotificationsSubscribed();

		// Drain a pending simulated report (bypasses thresholds). Do NOT return early: the baselines below must still advance, or the next delta spans two seconds and bCorruptReported stays latched across a clean tick.
		const int32 SimulatedRaw = PendingSimulatedReport.exchange(INDEX_NONE, std::memory_order_acquire);
		if (SimulatedRaw != INDEX_NONE)
		{
			FAudioDeviceHealthReport SimulatedReport = MakeReport(static_cast<EAudioDeviceHealthReason>(SimulatedRaw), 0.0);
			SimulatedReport.bIsSynthetic = true;
			// Bypass the session cap for synthetic events, and don't touch CurrentState, we don't want to suppress organic detection right after.
			EmitHealthReport(SimulatedReport);
		}

		// Reload the heartbeat after the resume drain may have re-baselined it, exactly once for the stall math (a second load could straddle a render-thread store and yield a negative duration). Same Now as the suspend gate above. Acquire pairs with OnRenderExit's release.
		const double LastExitSec = LastRenderExitSec.load(std::memory_order_acquire);
		const double StallMs     = (Now - LastExitSec) * 1000.0;
		const bool   bStalled    = StallMs > (double)EffectiveStallThresholdMs;

		// Diff the platform's cumulative underrun counter per tick; a burst means the render thread can't keep up. Skipped while stalled: a hung stream produces no underruns. Owner was loaded above.
		bool bStarvingThisTick = false;
		if (IAudioMixerPlatformInterface* Platform = Owner ? Owner->GetAudioMixerPlatform() : nullptr)
		{
			// Floor at 1: a hotfixed 0/negative threshold would make the (0 >= threshold) test fire every tick, a false Starved on healthy hardware.
			const int32 EffectiveUnderrunThreshold = FMath::Max(GAudioTelemetryUnderrunThreshold, 1);

#if !UE_BUILD_SHIPPING
			// Real-underrun injection: bump the genuine platform counter so the read below sees a real delta.
			if (ForceUnderrunUntilSec > 0.0 && Now < ForceUnderrunUntilSec)
			{
				Platform->GetDiagnosticState().DebugInjectOutputBufferUnderruns(EffectiveUnderrunThreshold);
			}
#endif // !UE_BUILD_SHIPPING
			const int32 UnderrunTotal = Platform->GetDiagnosticState().GetNumOutputBufferUnderruns();
			if (bUnderrunBaselineValid && !bStalled)
			{
				const int32 NewUnderruns = UnderrunTotal - LastUnderrunTotal;
				bStarvingThisTick = NewUnderruns >= EffectiveUnderrunThreshold;
			}
			LastUnderrunTotal = UnderrunTotal;
			bUnderrunBaselineValid = true;
		}

		// Capture fault onset BEFORE sustain confirmation so durations are true elapsed fault time; re-captured when the fault KIND changes (bFaultOnsetValid persists across Starved->Stalled). Cleared on return to Healthy.
		const bool bRawFault = bStalled || bStarvingThisTick;
		const EHealthState RawFaultKind = bStalled          ? EHealthState::Stalled
		                                : bStarvingThisTick ? EHealthState::Starved
		                                                    : EHealthState::Healthy;
		// Remember the closing episode's onset before any re-capture below: a stall can end on a tick that also
		// starts starving, and its Recovered must report the stall's real duration, not the refreshed onset.
		const double PrevFaultOnsetSec    = FaultOnsetSec;
		const bool   bPrevFaultOnsetValid = bFaultOnsetValid;
		if (bRawFault && (!bFaultOnsetValid || RawFaultKind != FaultOnsetKind))
		{
			FaultOnsetSec    = bStalled ? LastExitSec : Now;
			FaultOnsetKind   = RawFaultKind;
			bFaultOnsetValid = true;
		}

		// Sustain measured in WALL CLOCK from onset, not tick counts: a hitching game thread stretches tick-based windows (exactly when starvation correlates) and carried an off-by-one.
		const bool bStarvedSustained =
			   bStarvingThisTick
			&& bFaultOnsetValid
			&& FaultOnsetKind == EHealthState::Starved
			&& ((Now - FaultOnsetSec) * 1000.0) >= (double)EffectiveStarveSustainMs;

		// Stall takes precedence over starvation.
		EHealthState Desired = EHealthState::Healthy;
		if (bStalled) { Desired = EHealthState::Stalled; }
		else if (bStarvedSustained) { Desired = EHealthState::Starved; }

		if (Desired != CurrentState)
		{
			// Recovery edge: fire Recovered before leaving any reported bad state, including a change to a different bad state (Starved -> Stall), so every failure gets a paired close with the departing episode's duration (PrevFaultOnsetSec). Suppressed while a device loss is latched: the DeviceLost block owns the single authoritative close.
			if (CurrentState != EHealthState::Healthy && bReportedCurrent && !bDeviceLostReported)
			{
				const double DurationMs = bPrevFaultOnsetValid ? (Now - PrevFaultOnsetSec) * 1000.0
				                                               : (Now - StateEnteredAt) * 1000.0;
				Report(MakeReport(EAudioDeviceHealthReason::Recovered, DurationMs));
			}

			CurrentState = Desired;
			StateEnteredAt = Now;
			bReportedCurrent = false;
		}

		// Failure edge: fire once per state entry, respecting the per-session cap.
		if (!bReportedCurrent && CurrentState != EHealthState::Healthy && EventsThisSession < GAudioTelemetryMaxEventsPerSession)
		{
			const double DurationMs = bFaultOnsetValid ? (Now - FaultOnsetSec) * 1000.0 : 0.0;
			const EAudioDeviceHealthReason Reason =
				(CurrentState == EHealthState::Stalled) ? EAudioDeviceHealthReason::Stall
				                                        : EAudioDeviceHealthReason::Starved;
			Report(MakeReport(Reason, DurationMs));
			bReportedCurrent = true;
		}

		// Episode over: clear the onset so the next episode captures a fresh one.
		if (!bRawFault && CurrentState == EHealthState::Healthy)
		{
			bFaultOnsetValid = false;
			FaultOnsetKind   = EHealthState::Healthy;

#if !UE_BUILD_SHIPPING
			// Injected episode fully closed and its window expired: stop tagging organic reports synthetic.
			if (ForceUnderrunUntilSec <= 0.0 || Now >= ForceUnderrunUntilSec)
			{
				bForcedUnderrunEpisodeActive = false;
			}
#endif // !UE_BUILD_SHIPPING
		}

		// A swap parked on the null renderer keeps callbacks firing with no underruns, so neither detector above sees it though output goes nowhere. Report only after stuck past au.Telemetry.NullRenderStuckMs.
		bool bOnNullDevice = false;
		if (IAudioMixerPlatformInterface* Platform = Owner ? Owner->GetAudioMixerPlatform() : nullptr)
		{
			bOnNullDevice = Platform->IsUsingNullDevice();
		}

		if (bOnNullDevice)
		{
			if (NullDeviceEnteredAt == 0.0)
			{
				NullDeviceEnteredAt = Now;
			}
			const double OnNullMs = (Now - NullDeviceEnteredAt) * 1000.0;
			// Suppress while a device loss is latched: an unplug parks on the null device, so the DeviceLost block owns that single episode's failure and Recovered. Emitting NullRenderFallback here too would leave an unpaired failure, since its Recovered is suppressed below.
			if (!bNullRenderReported
				&& !bDeviceLostReported
				&& OnNullMs >= (double)EffectiveNullRenderStuckMs
				&& EventsThisSession < GAudioTelemetryMaxEventsPerSession)
			{
				Report(MakeReport(EAudioDeviceHealthReason::NullRenderFallback, OnNullMs));
				bNullRenderReported = true;
			}
		}
		else
		{
			// Recovered onto real hardware. Only close if we reported the stuck state, uncapped, and suppress while a device loss is latched (else an unplug via null emits two back-to-back Recovereds).
			if (bNullRenderReported && !bDeviceLostReported)
			{
				const double OnNullMs = (Now - NullDeviceEnteredAt) * 1000.0;
				Report(MakeReport(EAudioDeviceHealthReason::Recovered, OnNullMs));
			}
			NullDeviceEnteredAt = 0.0;
			bNullRenderReported = false;
		}

		// OnDeviceLost latched the loss and reported the edge. Fire the single paired Recovered once back on real hardware, sustained briefly so we don't call it mid-swap. Uncapped.
		if (bDeviceLostReported)
		{
			// Sustain "healthy" this long before declaring recovery.
			const double DeviceLostRecoverySettleSec = 1.0;

			// "Healthy" requires an actual render callback after the loss (LastExitSec > DeviceLostAt), not just "not stalled": a 1-2s swap gap stays under the stall threshold, so the stall flag alone would declare recovery mid-swap with a near-zero outage.
			if (!bStalled && !bOnNullDevice && LastExitSec > DeviceLostAt)
			{
				if (DeviceLostHealthySince == 0.0)
				{
					DeviceLostHealthySince = Now;
				}
				else if ((Now - DeviceLostHealthySince) >= DeviceLostRecoverySettleSec)
				{
					// Report the TRUE outage: loss onset -> first-healthy, NOT -> now (the settle window is only a debounce; folding it in would inflate every outage by ~DeviceLostRecoverySettleSec).
					Report(MakeReport(EAudioDeviceHealthReason::Recovered, (DeviceLostHealthySince - DeviceLostAt) * 1000.0));
					bDeviceLostReported    = false;
					DeviceLostAt           = 0.0;
					DeviceLostHealthySince = 0.0;
				}
			}
			else
			{
				// Still stalled or on the null device, not recovered; restart the settle window.
				DeviceLostHealthySince = 0.0;
			}
		}

		// Fire once when the render thread starts producing non-finite buffers. Re-arm requires a RUN of clean ticks (GCorruptRearmCleanTicks); an intermittently-corrupt source would otherwise exhaust MaxEventsPerSession in ~20s.
		const int32 NonFiniteTotal = NonFiniteRenderEvents.load(std::memory_order_relaxed);
		const bool bCorruptThisTick = (NonFiniteTotal != LastNonFiniteTotal);
		LastNonFiniteTotal = NonFiniteTotal;
		if (bCorruptThisTick)
		{
			CleanTicksSinceCorrupt = 0;
			if (!bCorruptReported && EventsThisSession < GAudioTelemetryMaxEventsPerSession)
			{
				Report(MakeReport(EAudioDeviceHealthReason::Corrupt, 0.0));
				bCorruptReported = true;
			}
		}
		else if (bCorruptReported)
		{
			if (++CleanTicksSinceCorrupt >= GCorruptRearmCleanTicks)
			{
				bCorruptReported       = false;
				CleanTicksSinceCorrupt = 0;
			}
		}

		return true;
	}

	void FAudioOutputWatchdog::CloseOpenEpisodesForSuspend(const double Now)
	{
		check(IsInGameThread());

		// Mirror Tick's recovery suppression: a latched device loss owns the single authoritative close, so stall/null Recovereds stay suppressed under it. Durations are the outage SO FAR (suspension cuts the episode short). Recovered is cap-exempt.
		if (bDeviceLostReported)
		{
			Report(MakeReport(EAudioDeviceHealthReason::Recovered, (Now - DeviceLostAt) * 1000.0));
			return;
		}

		if (CurrentState != EHealthState::Healthy && bReportedCurrent)
		{
			const double DurationMs = bFaultOnsetValid ? (Now - FaultOnsetSec) * 1000.0 : (Now - StateEnteredAt) * 1000.0;
			Report(MakeReport(EAudioDeviceHealthReason::Recovered, DurationMs));
		}

		if (bNullRenderReported)
		{
			Report(MakeReport(EAudioDeviceHealthReason::Recovered, (Now - NullDeviceEnteredAt) * 1000.0));
		}
	}

	void FAudioOutputWatchdog::ResetTransientDetectionState()
	{
		check(IsInGameThread());

		// Cancel any in-flight forced-underrun injection so going inert truly stops all activity.
#if !UE_BUILD_SHIPPING
		ForceUnderrunUntilSec        = 0.0;
		bForcedUnderrunEpisodeActive = false;
#endif // !UE_BUILD_SHIPPING

		// Detection inputs: always reset so a post-gap tick doesn't read the gap as a fault.
		bUnderrunBaselineValid = false;   // force a fresh underrun baseline rather than a stale delta
		LastNonFiniteTotal     = NonFiniteRenderEvents.load(std::memory_order_relaxed); // avoid a phantom Corrupt edge

		// Reported-episode latches: always cleared. Callers that must not lose a paired Recovered (suspend) close open episodes first; a stale latch here would resurface as a false edge on the next live tick (e.g. a pre-gap NullDeviceEnteredAt firing an instant NullRenderFallback).
		CurrentState           = EHealthState::Healthy;
		bReportedCurrent       = false;
		bFaultOnsetValid       = false;
		FaultOnsetKind         = EHealthState::Healthy;
		bCorruptReported       = false;
		CleanTicksSinceCorrupt = 0;
		NullDeviceEnteredAt    = 0.0;
		bNullRenderReported    = false;
		DeviceLostAt           = 0.0;
		bDeviceLostReported    = false;
		DeviceLostHealthySince = 0.0;

		// EventsThisSession is deliberately NOT reset: the cap must survive a killswitch flap or app suspend, else toggling au.Telemetry.Enabled would launder a client's spam budget.
	}

	// Touch atomics only (no game-thread assertion): on iOS these lifecycle delegates are marshaled to the game thread, but atomics keep this correct even if another platform broadcasts off-thread, and defer game-thread work to Tick.
	void FAudioOutputWatchdog::HandleAppSuspend()
	{
		bAppSuspended.store(true, std::memory_order_release);
	}

	void FAudioOutputWatchdog::HandleAppResume()
	{
		// Re-baseline the heartbeat now so we don't measure the suspension as a stall if the next Tick beats the render thread back (Tick re-baselines again on drain; harmless).
		LastRenderExitSec.store(FPlatformTime::Seconds(), std::memory_order_release);
		bAppResumePending.store(true, std::memory_order_release);
		bAppSuspended.store(false, std::memory_order_release);
	}

	FAudioDeviceHealthReport FAudioOutputWatchdog::MakeReport(const EAudioDeviceHealthReason Reason, const double DurationMs) const
	{
		FAudioDeviceHealthReport R;
		R.Reason = Reason;
		// Clamp defensively: a negative duration (onset/now out of order) would corrupt any analytics aggregate on this column. The ordering bug is fixed at the call site, this is a backstop.
		R.DurationMs = FMath::Max(0.0, DurationMs);

#if !UE_BUILD_SHIPPING
		// ForceUnderruns reports travel the organic path; tag here to cover both the Starved edge and its close.
		R.bIsSynthetic = bForcedUnderrunEpisodeActive;
#endif // !UE_BUILD_SHIPPING

		// Reserved schema placeholder: 0 until the peak/loudness heuristic lands (see OnRenderExit); kept in the schema now so downstream queries don't migrate when we populate it.
		R.LastBufferPeak = 0.0f;
		R.ActiveSources = ActiveSourcesAtLastRender.load(std::memory_order_relaxed);
		R.SessionTimeSec = FPlatformTime::Seconds() - SessionStartSec;

		const FMixerDevice* const Owner = OwnerAtomic.load(std::memory_order_acquire);
		if (Owner)
		{
			if (IAudioMixerPlatformInterface* Platform = Owner->GetAudioMixerPlatform())
			{
				R.PlatformApi = Platform->GetPlatformApi();

				// Device id/geometry from the watchdog's own snapshot (refreshed each Tick from the lock-free swap queue; see UpdateDeviceSnapshot).
				const FDeviceSnapshot& Info = DeviceSnapshot;
				// R.DeviceName intentionally left empty: the OS device name is user-renamable free text (PII/EGPI) and diagnostically weak, so the snapshot omits it; the field stays in the schema, shipping empty until identity moves to non-PII keys.
				R.AudioDeviceId = Info.DeviceId;
				R.SampleRate    = Info.SampleRate;
				R.NumChannels   = Info.NumChannels;
			}
		}
		return R;
	}

	void FAudioOutputWatchdog::Report(const FAudioDeviceHealthReport& R)
	{
		// The cap bounds FAILURE reports only; a paired Recovered isn't counted (its episode was already counted, and Recovered sites are exempt from the cap GATE). Total events stay bounded at 2 * MaxEventsPerSession.
		if (R.Reason != EAudioDeviceHealthReason::Recovered)
		{
			++EventsThisSession;
		}
		EmitHealthReport(R);
	}
}

#else // UE_AUDIO_ENABLE_ANALYTICS

namespace Audio
{
	// Analytics compiled out; the delegate still exists so external subscribers (e.g. the FortAnalytics bridge) link cleanly, but nothing is ever broadcast to it.
	FOnAudioDeviceHealthEvent& FAudioOutputWatchdog::OnHealthEvent()
	{
		static FOnAudioDeviceHealthEvent HealthEvent;
		return HealthEvent;
	}
}

#endif // UE_AUDIO_ENABLE_ANALYTICS
