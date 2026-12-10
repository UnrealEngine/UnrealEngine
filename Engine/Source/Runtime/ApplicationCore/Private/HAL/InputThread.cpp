// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/InputThread.h"

#include "Algo/Sort.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "CoreGlobals.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/InputThreadPollPolicy.h"
#include "HAL/PlatformAffinity.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformTLS.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "HAL/UnrealMemory.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

#include <atomic>

DEFINE_LOG_CATEGORY(LogInputThread);

static TAutoConsoleVariable<int32> CVarInputThreadHz(
	TEXT("input.Thread.Hz"),
	120,
	TEXT("Target tick rate of the dedicated input thread in Hz. Only used when input.UseInputThread is set."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarUseInputThread(
	TEXT("input.UseInputThread"),
	1,
	TEXT("Whether the dedicated input thread should be running.\n")
	TEXT("Takes effect immediately once FInputThread::Startup has run: setting 1 spawns the thread, 0 stops and joins it.\n")
	TEXT("Override at startup with -InputThread / -NoInputThread on the command line"),
	ECVF_Default);

static TAutoConsoleVariable<bool>
CVarInputThreadPreciseTickPacing(
	TEXT("input.Thread.PreciseTickPacing"),
	true,
	TEXT("true (default): schedule each input thread poll against an absolute deadline, sleep on a high resolution timer and spin the last ")
	TEXT("input.Thread.SpinWindowMs, so polls land evenly at input.Thread.Hz.\n")
	TEXT("false: the previous pacing, which waits whole milliseconds measured from the end of the last poll. Kept as a rollback; its polls are unevenly spaced."),
	ECVF_Default);

// Desktop spends a little CPU on every tick to land polls on time. 
static TAutoConsoleVariable<float> CVarInputThreadSpinWindowMs(
	TEXT("input.Thread.SpinWindowMs"),
	PLATFORM_DESKTOP ? 1.0f : 0.0f,
	TEXT("Milliseconds before each input thread tick at which the thread stops sleeping and spins until the tick.\n")
	TEXT("A sleep can wake late, so this window must cover that lateness for polls to land on time. Larger costs more CPU on every tick. Capped at half a tick of the input.Thread.Hz update rate.\n")
	TEXT("0: sleep straight to the tick, so each poll lands as late as the sleep wakes."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarInputThreadPauseAtGameThreadHz(
	TEXT("input.Thread.PauseAtGameThreadHz"),
	-1,
	TEXT("Pauses the input thread's own polling while the game thread runs at or above this many frames per second (the median frame time over 32 frames), ")
	TEXT("and resumes it below 90% of that. The game thread polls the devices right before every frame's drain, so at that rate the thread's polls only add CPU. ")
	TEXT("The pipeline stays up while paused, so async input consumers keep receiving input.\n")
	TEXT("-1 (default): one less than input.Thread.Hz, so the thread pauses once the game thread polls at least as often as it would.\n")
	TEXT("0: never pause for the frame rate."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarInputThreadForcePollState(
	TEXT("input.Thread.ForcePollState"),
	-1,
	TEXT("Debug override of the input thread's poll pause requests (input.Thread.DumpState and ShowDebug InputThread list who holds them).\n")
	TEXT("-1 (default): the requests decide.\n")
	TEXT("0: the thread's polling is paused whatever the requests say.\n")
	TEXT("1: the thread polls at input.Thread.Hz whatever the requests say."),
	ECVF_Default);

static TAutoConsoleVariable<bool> CVarInputThreadHitchWatchdog(
	TEXT("input.Thread.HitchWatchdog"),
	true,
	TEXT("While the input thread's polling is paused, poll at input.Thread.Hz in place of the game thread whenever it goes without polling for twice its recent ")
	TEXT("frame time (at least two input thread ticks, at most 50ms), as in a hitch, so input during the stall is still sampled and timestamped when it happens.\n")
	TEXT("false: a paused input thread does not poll until the pause ends."),
	ECVF_Default);

TRACE_DECLARE_INT_COUNTER(InputThreadPollMode, TEXT("InputThread/PollMode"));
TRACE_DECLARE_INT_COUNTER(InputThreadPauseRequests, TEXT("InputThread/PauseRequests"));

namespace UE::InputThread::PauseReasons
{
	const FName GameThreadFrameRate("GameThreadFrameRate");
}

namespace UE::InputThread::Private
{
	/** The running input thread's FPlatformTLS id; 0 while it is not running. */
	static std::atomic<uint32> GInputThreadId { 0 };

	// Written by the game thread's polls, read by the paused input thread's hitch watchdog.
	static std::atomic<double> GLastGameThreadPollSeconds { 0.0 };
	static std::atomic<double> GGameThreadFrameSeconds { 0.0 };

	// Published by the input thread for FInputThread::GetDebugState.
	static std::atomic<uint8> GPollMode { uint8(EInputThreadPollMode::Stopped) };
	static std::atomic<double> GLastInputThreadPollSeconds { 0.0 };
	static std::atomic<int32> GInputThreadPollsPerSecond { 0 };
	static std::atomic<int32> GWatchdogPollsPerSecond { 0 };

	static void SetPollMode(EInputThreadPollMode Mode)
	{
		GPollMode.store(uint8(Mode), std::memory_order_relaxed);
		TRACE_COUNTER_SET(InputThreadPollMode, int64(Mode));
	}

	static EInputThreadForcedPollState GetForcedPollState()
	{
		switch (CVarInputThreadForcePollState.GetValueOnAnyThread())
		{
		case 0:  return EInputThreadForcedPollState::Paused;
		case 1:  return EInputThreadForcedPollState::Polling;
		default: return EInputThreadForcedPollState::None;
		}
	}

	// The frame rate at or above which the game thread's polls pause the thread's. input.Thread.Hz is the one source of
	// truth: by default the pause engages once the game thread polls at least as often as the thread would, less one
	// frame per second of slack so a game thread capped at the thread's rate still qualifies, and a project that changes
	// the thread's rate moves the threshold with it. Game thread only (reads game-thread CVar values).
	static int32 GetPauseThresholdHz(bool* bOutFromTickHz = nullptr)
	{
		const int32 Configured = CVarInputThreadPauseAtGameThreadHz.GetValueOnGameThread();
		const bool bFromTickHz = Configured < 0;
		if (bOutFromTickHz)
		{
			*bOutFromTickHz = bFromTickHz;
		}
		return bFromTickHz ? FMath::Max(0, CVarInputThreadHz.GetValueOnGameThread() - 1) : Configured;
	}

	// How often a paused input thread with the hitch watchdog off wakes, only to notice the watchdog being turned on.
	static constexpr double PausedRecheckSeconds = 0.1;

	/**
	 * Sleeps the input thread until each tick's deadline, then spins the rest of the way.
	 *
	 * On Windows, Sleep() and event waits wake only on the system timer tick: 1ms at best with timeBeginPeriod(1), and about
	 * 15.6ms when Windows 11 stops honoring timeBeginPeriod for a minimized or occluded window. A high resolution waitable
	 * timer wakes close to its due time either way. Other platforms already sleep in microseconds through SleepNoStats.
	 */
	class FInputThreadSleeper
	{
	public:
		FInputThreadSleeper();
		~FInputThreadSleeper();

		FInputThreadSleeper(const FInputThreadSleeper&) = delete;
		FInputThreadSleeper& operator=(const FInputThreadSleeper&) = delete;

		/**
		 * Sleeps until SpinWindowSeconds before DeadlineSeconds (on the FPlatformTime::Seconds clock), then spins until the
		 * deadline. Returns early once bStopRequested is set.
		 */
		void WaitUntil(double DeadlineSeconds, double SpinWindowSeconds, const std::atomic<bool>& bStopRequested);

		/** Cuts a sleep in progress short, so stopping the thread does not wait out the rest of the tick. */
		void Wake();

	private:
#if PLATFORM_WINDOWS
		HANDLE Timer = nullptr;
		HANDLE WakeEvent = nullptr;
#else
		FEventRef WakeEvent;
#endif
	};

#if PLATFORM_WINDOWS
	FInputThreadSleeper::FInputThreadSleeper()
	{
		// Manual reset, because SetWaitableTimer is documented to reset a manual-reset timer, so a signal left over from
		// a sleep that Wake() ended cannot end the next one.
		Timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_MANUAL_RESET | CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
		if (!Timer)
		{
			// Windows before 10 version 1803 rejects the high resolution flag.
			UE_LOGF(LogInputThread, Warning, "High resolution waitable timers are not available (error %u). Input thread sleeps will wake on the system timer tick.", uint32(GetLastError()));
			Timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_MANUAL_RESET, TIMER_ALL_ACCESS);
		}
		checkf(Timer, TEXT("Could not create the input thread's waitable timer (%u)"), GetLastError());

		WakeEvent = CreateEventW(nullptr, false, false, nullptr);
		checkf(WakeEvent, TEXT("Could not create the input thread's wake event (%u)"), GetLastError());
	}

	FInputThreadSleeper::~FInputThreadSleeper()
	{
		if (Timer)
		{
			CloseHandle(Timer);
		}
		if (WakeEvent)
		{
			CloseHandle(WakeEvent);
		}
	}

	void FInputThreadSleeper::Wake()
	{
		SetEvent(WakeEvent);
	}
#else
	FInputThreadSleeper::FInputThreadSleeper()
		: WakeEvent(EEventMode::AutoReset)
	{
	}

	FInputThreadSleeper::~FInputThreadSleeper() = default;

	void FInputThreadSleeper::Wake()
	{
		WakeEvent->Trigger();
	}
#endif

	void FInputThreadSleeper::WaitUntil(double DeadlineSeconds, double SpinWindowSeconds, const std::atomic<bool>& bStopRequested)
	{
		const double SleepSeconds = DeadlineSeconds - SpinWindowSeconds - FPlatformTime::Seconds();
		if (SleepSeconds > 0.0)
		{
#if PLATFORM_WINDOWS
			// A negative due time is relative to now, in 100ns units.
			LARGE_INTEGER DueTime;
			DueTime.QuadPart = -FMath::Max<int64>(1, int64(SleepSeconds * 10'000'000.0));
			DWORD Result = WAIT_FAILED;
			if (SetWaitableTimer(Timer, &DueTime, 0, nullptr, nullptr, false))
			{
				const HANDLE Handles[] = { WakeEvent, Timer };
				Result = WaitForMultipleObjects(UE_ARRAY_COUNT(Handles), Handles, false, INFINITE);
			}

			if (Result == WAIT_OBJECT_0)
			{
				return;
			}
			if (Result != WAIT_OBJECT_0 + 1)
			{
				// The timer could not be used. A millisecond wait on the wake event is less precise, but Wake() still
				// ends it and it does not spin.
				ensureMsgf(false, TEXT("Input thread waitable timer failed (%u, error %u)"), Result, GetLastError());
				if (WaitForSingleObject(WakeEvent, DWORD(SleepSeconds * 1000.0)) == WAIT_OBJECT_0)
				{
					return;
				}
			}
#else
			// Wait the whole milliseconds on the event so Wake() ends the sleep at once. Rounding down keeps the wait from
			// overshooting; the sub-millisecond rest goes to SleepNoStats, which most of these platforms resolve in microseconds.
			const uint32 WaitMs = uint32(SleepSeconds * 1000.0);
			if (WaitMs > 0 && WakeEvent->Wait(WaitMs))
			{
				return;
			}
			const double RemainingSeconds = DeadlineSeconds - SpinWindowSeconds - FPlatformTime::Seconds();
			if (RemainingSeconds > 0.0)
			{
				FPlatformProcess::SleepNoStats(float(RemainingSeconds));
			}
#endif
		}

		// The sleep can wake late, or slightly early on a different clock, so spin to the deadline on this clock. The
		// pause eases the spin on the core's hyperthread sibling. No YieldThread: SwitchToThread gives the core to any
		// ready thread for up to a scheduling quantum, so with every core busy it made polls land milliseconds late.
		while (FPlatformTime::Seconds() < DeadlineSeconds && !bStopRequested.load(std::memory_order_relaxed))
		{
			FPlatformProcess::Yield();
		}
	}

	class FInputThreadRunnable final : public FRunnable
	{
	public:
		FInputThreadRunnable()
			: LegacyWakeEvent(EEventMode::AutoReset)
		{
			check(IsInGameThread());

			Thread = FRunnableThread::Create(
				this,
				TEXT("InputThread"),
				128 * 1024,
				TPri_AboveNormal,
				FPlatformAffinity::GetInputThreadAffinityMask(),
				EThreadCreateFlags::None);

			check(Thread);
		}

		virtual ~FInputThreadRunnable() override
		{
			check(IsInGameThread());

			bStopRequested.store(true, std::memory_order_release);
			TriggerWake();

			if (Thread)
			{
				Thread->WaitForCompletion();
				delete Thread;
				Thread = nullptr;
			}
		}

		// FRunnable
		virtual bool Init() override
		{
			NextTickSeconds = FPlatformTime::Seconds();
			LegacyLastTickSeconds = NextTickSeconds;
			return true;
		}

		virtual uint32 Run() override
		{
			// Cleared before the thread exits, so a stopped thread's id can never be reused by another thread
			// that then passes IsInInputThread.
			GInputThreadId.store(FPlatformTLS::GetCurrentThreadId(), std::memory_order_release);
			ON_SCOPE_EXIT
			{
				GInputThreadId.store(0, std::memory_order_release);
			};

			RateWindowStartSeconds = FPlatformTime::Seconds();

			while (!bStopRequested.load(std::memory_order_acquire))
			{
				const double TickSeconds = 1.0 / FMath::Max(1.0, double(CVarInputThreadHz.GetValueOnAnyThread()));

				bool bWatchdogPoll = false;
				if (FInputThread::IsPollingPaused())
				{
					const double PausedSeconds = FPlatformTime::Seconds();
					PublishPollRates(PausedSeconds);

					double WakeSeconds = PausedSeconds + PausedRecheckSeconds;
					if (CVarInputThreadHitchWatchdog.GetValueOnAnyThread())
					{
						const double StallSeconds = GetGameThreadStallSeconds(GGameThreadFrameSeconds.load(std::memory_order_relaxed), TickSeconds);
						WakeSeconds = GLastGameThreadPollSeconds.load(std::memory_order_relaxed) + StallSeconds;
						bWatchdogPoll = PausedSeconds >= WakeSeconds;
					}

					if (!bWatchdogPoll)
					{
						SetPollMode(EInputThreadPollMode::Paused);
						// RemovePollPauseRequest and Stop both wake this. The schedule restarts from then, so the first
						// polls after a pause do not run back to back to catch up.
						Sleeper.WaitUntil(WakeSeconds, 0.0, bStopRequested);
						NextTickSeconds = FPlatformTime::Seconds();
						continue;
					}
				}

				SetPollMode(bWatchdogPoll ? EInputThreadPollMode::WatchdogPolling : EInputThreadPollMode::Polling);

				const double PollStartSeconds = FPlatformTime::Seconds();
				{
					// Scope the poll only (not the wait below) so the InputThread track in Unreal
					// Insights reflects actual work per tick rather than idle time between ticks.
					TRACE_CPUPROFILER_EVENT_SCOPE(FInputThread::Tick);
					TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(FInputThread::HitchWatchdogPoll, bWatchdogPoll);

					// Poll all devices, which will place any input events into the consumer's queues
					FGenericPlatformInputPump::Get().PollAllDevices();
				}

				const double NowSeconds = FPlatformTime::Seconds();
				GLastInputThreadPollSeconds.store(NowSeconds, std::memory_order_relaxed);
				++RateWindowPolls;
				if (bWatchdogPoll)
				{
					++RateWindowWatchdogPolls;
				}
				PublishPollRates(NowSeconds);

				// Tracked on every tick so a runtime switch to the rollback pacing starts from a current timestamp.
				const double ActualDt = NowSeconds - LegacyLastTickSeconds;
				LegacyLastTickSeconds = NowSeconds;

				if (!CVarInputThreadPreciseTickPacing.GetValueOnAnyThread())
				{
					// Rollback: the previous pacing, unchanged.
					if (ActualDt < TickSeconds)
					{
						const uint32 WaitMs = uint32(FMath::CeilToInt32((TickSeconds - ActualDt) * 1000.0));
						LegacyWakeEvent->Wait(WaitMs);
					}
					continue;
				}

				// Advance an absolute deadline, so a late wake shortens the next wait instead of pushing every later
				// tick back. When this poll started more than half a tick late, restart the schedule from the poll's
				// start instead of polling back to back to catch up. Measuring from the start keeps the poll's own
				// duration from counting as lateness, and also resyncs the schedule after a switch from the rollback pacing.
				NextTickSeconds += TickSeconds;
				if (NextTickSeconds < PollStartSeconds + TickSeconds * 0.5)
				{
					NextTickSeconds = PollStartSeconds + TickSeconds;
				}

				// Capped at half a tick so a high input.Thread.Hz or a large window cannot turn the wait into a constant spin.
				const double SpinWindowSeconds = FMath::Clamp(double(CVarInputThreadSpinWindowMs.GetValueOnAnyThread()) * 0.001, 0.0, TickSeconds * 0.5);
				Sleeper.WaitUntil(NextTickSeconds, SpinWindowSeconds, bStopRequested);
			}

			return 0;
		}

		virtual void Stop() override
		{
			bStopRequested.store(true, std::memory_order_release);
			TriggerWake();
		}

		virtual void Exit() override
		{
			// No work on Exit(): the OS thread is joined and deleted in ~FInputThreadRunnable, not here.
		}

		void TriggerWake()
		{
			Sleeper.Wake();
			LegacyWakeEvent->Trigger();
		}

	private:
		// Publishes the last whole second's poll counts for FInputThread::GetDebugState. Thread only.
		void PublishPollRates(double NowSeconds)
		{
			if (NowSeconds - RateWindowStartSeconds < 1.0)
			{
				return;
			}
			GInputThreadPollsPerSecond.store(RateWindowPolls, std::memory_order_relaxed);
			GWatchdogPollsPerSecond.store(RateWindowWatchdogPolls, std::memory_order_relaxed);
			RateWindowPolls = 0;
			RateWindowWatchdogPolls = 0;
			RateWindowStartSeconds = NowSeconds;
		}

		FRunnableThread*    Thread = nullptr;
		FInputThreadSleeper Sleeper;
		std::atomic<bool>   bStopRequested { false };
		double              NextTickSeconds = 0.0;
		double              RateWindowStartSeconds = 0.0;
		int32               RateWindowPolls = 0;
		int32               RateWindowWatchdogPolls = 0;

		// Only used by the rollback pacing (input.Thread.PreciseTickPacing 0).
		FEventRef           LegacyWakeEvent;
		double              LegacyLastTickSeconds = 0.0;
	};

	static TUniquePtr<FInputThreadRunnable> GInputThread;
	
	static std::atomic<bool> GInputThreadRunning { false };

	// Total of every held request, read by the thread. The per-reason counts are game thread only.
	static std::atomic<int32> GPollPauseRequests { 0 };
	static TMap<FName, int32> GPollPauseReasons;

	static FString PollPauseReasonsToString()
	{
		TStringBuilder<256> Builder;
		for (const TPair<FName, int32>& Reason : GPollPauseReasons)
		{
			if (Builder.Len() > 0)
			{
				Builder << TEXT(", ");
			}
			Builder << Reason.Key;
			if (Reason.Value > 1)
			{
				Builder << TEXT(" x") << Reason.Value;
			}
		}
		return Builder.ToString();
	}

	// Game thread only.
	static FFrameRatePollPausePolicy GFrameRatePollPause;
	static bool GHoldsFrameRatePollPause = false;
	static uint64 GLastPolledFrame = 0;
	static double GFirstPollOfFrameSeconds = 0.0;

	void FFrameRatePollPausePolicy::AddFrame(double FrameSeconds, double ThresholdHz)
	{
		if (ThresholdHz <= 0.0)
		{
			bWantsPause = false;
		}

		WindowFrameSeconds[NumWindowFrames++] = FrameSeconds;
		if (NumWindowFrames < WindowFrames)
		{
			return;
		}
		NumWindowFrames = 0;

		double SortedFrameSeconds[WindowFrames];
		FMemory::Memcpy(SortedFrameSeconds, WindowFrameSeconds, sizeof(SortedFrameSeconds));
		Algo::Sort(MakeArrayView(SortedFrameSeconds));
		MedianFrameSeconds = 0.5 * (SortedFrameSeconds[WindowFrames / 2 - 1] + SortedFrameSeconds[WindowFrames / 2]);

		if (ThresholdHz > 0.0)
		{
			const double MedianHz = MedianFrameSeconds > 0.0 ? 1.0 / MedianFrameSeconds : TNumericLimits<double>::Max();
			bWantsPause = MedianHz >= (bWantsPause ? ThresholdHz * ResumeFraction : ThresholdHz);
		}
	}

	void FFrameRatePollPausePolicy::Reset()
	{
		NumWindowFrames = 0;
		MedianFrameSeconds = 0.0;
		bWantsPause = false;
	}

	double GetGameThreadStallSeconds(double GameThreadFrameSeconds, double InputTickSeconds)
	{
		return FMath::Min(FMath::Max(2.0 * GameThreadFrameSeconds, 2.0 * InputTickSeconds), MaxGameThreadStallSeconds);
	}

	static void SetFrameRatePollPause(bool bPause)
	{
		if (bPause == GHoldsFrameRatePollPause)
		{
			return;
		}

		GHoldsFrameRatePollPause = bPause;
		if (bPause)
		{
			FInputThread::AddPollPauseRequest(PauseReasons::GameThreadFrameRate);
		}
		else
		{
			FInputThread::RemovePollPauseRequest(PauseReasons::GameThreadFrameRate);
		}
	}

	static void ResetGameThreadPollTracking()
	{
		GFrameRatePollPause.Reset();
		SetFrameRatePollPause(false);
		GLastPolledFrame = 0;
		GFirstPollOfFrameSeconds = 0.0;
		GGameThreadFrameSeconds.store(0.0, std::memory_order_relaxed);
	}

	void OnGameThreadPoll()
	{
		check(IsInGameThread());

		const double NowSeconds = FPlatformTime::Seconds();
		GLastGameThreadPollSeconds.store(NowSeconds, std::memory_order_relaxed);

		bool bThresholdFromTickHz = false;
		const int32 ThresholdHz = GetPauseThresholdHz(&bThresholdFromTickHz);
		if (ThresholdHz <= 0)
		{
			SetFrameRatePollPause(false);
		}

		// Some frames poll more than once; only the first poll of each frame measures the frame time.
		if (GFrameCounter == GLastPolledFrame)
		{
			return;
		}
		if (GFirstPollOfFrameSeconds > 0.0)
		{
			GFrameRatePollPause.AddFrame(NowSeconds - GFirstPollOfFrameSeconds, double(ThresholdHz));
			const double MedianFrameSeconds = GFrameRatePollPause.GetMedianFrameSeconds();
			GGameThreadFrameSeconds.store(MedianFrameSeconds, std::memory_order_relaxed);
			if (GFrameRatePollPause.WantsPause() != GHoldsFrameRatePollPause)
			{
				UE_LOGF(LogInputThread, Log, "InputThread: the game thread runs at %.0f Hz, %ls the %d Hz pause threshold (%ls).",
					MedianFrameSeconds > 0.0 ? 1.0 / MedianFrameSeconds : 0.0, GFrameRatePollPause.WantsPause() ? TEXT("at or above") : TEXT("below"), ThresholdHz,
					bThresholdFromTickHz ? TEXT("input.Thread.Hz - 1") : TEXT("input.Thread.PauseAtGameThreadHz"));
				SetFrameRatePollPause(GFrameRatePollPause.WantsPause());
			}
		}
		GLastPolledFrame = GFrameCounter;
		GFirstPollOfFrameSeconds = NowSeconds;
	}

	// True between FInputThread::Startup and Shutdown. Gates the input.UseInputThread CVar sink
	// so a runtime toggle before Startup / after Shutdown doesn't spawn a stray thread. Game
	// thread only.
	static bool GInputSystemInitialized = false;

	static bool AllowHeadlessInputThread()
	{
		static const bool bAllowHeadless = FParse::Param(FCommandLine::Get(), TEXT("AllowHeadlessInputThread"));
		return bAllowHeadless;
	}

	// Apply -InputThread / -NoInputThread command line overrides to the CVar. Called once
	// at Startup so the override is in effect when Startup samples the CVar.
	static void ApplyCommandLineOverrides()
	{
		const TCHAR* CmdLine = FCommandLine::Get();
		if (FParse::Param(CmdLine, TEXT("NoInputThread")))
		{
			CVarUseInputThread->Set(0, ECVF_SetByCommandline);
		}
		else if (FParse::Param(CmdLine, TEXT("InputThread")))
		{
			CVarUseInputThread->Set(1, ECVF_SetByCommandline);
		}
	}
}

bool FInputThread::ShouldCreateInputThread()
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		UE_LOGF(LogInputThread, Log, "InputThread disabled: multithreading is not supported.");
		return false;
	}

	// Only certain platforms can opt into multi-threaded input for now
	if (!FPlatformMisc::AllowInputThread())
	{
		UE_LOGF(LogInputThread, Log, "InputThread disabled: platform has not opted in via FPlatformMisc::AllowInputThread.");
		return false;
	}
	
#if !UE_BUILD_SHIPPING
	// -AllowHeadlessInputThread will force the input thread to be created, even in a headless app
	// This can be useful for automated testing where you want to run a full test process using the input
	// thread pipeline to validate possession/input processing pipelines
	if (UE::InputThread::Private::AllowHeadlessInputThread())
	{
		UE_LOGF(LogInputThread, Log, "InputThread headless/unattended checks bypassed: -AllowHeadlessInputThread is on the command line.");
		return true;
	}
#endif
	
	// Skip apps that can't render or otherwise can't provide input
	if (!FApp::CanEverRender())
	{
		UE_LOGF(LogInputThread, Log, "InputThread disabled: app cannot render (headless).");
		return false;
	}
	if (IsRunningCommandlet())
	{
		UE_LOGF(LogInputThread, Log, "InputThread disabled: running as a commandlet.");
		return false;
	}
	if (FApp::IsUnattended() && !FApp::AllowUnattendedInput())
	{
		UE_LOGF(LogInputThread, Log, "InputThread disabled: app is unattended and unattended input is not allowed.");
		return false;
	}
	return true;
}

bool FInputThread::IsUsingInputThread()
{
	return CVarUseInputThread.GetValueOnAnyThread() != 0;
}

bool FInputThread::IsInputPipelineEnabled()
{
	return IsUsingInputThread() && ShouldCreateInputThread();
}

void FInputThread::SetUseInputThread(bool bInUseInputThread)
{
	CVarUseInputThread->Set(bInUseInputThread ? 1 : 0, ECVF_SetByCode);
}

void FInputThread::StartThreadIfWanted()
{
	check(IsInGameThread());

	if (UE::InputThread::Private::GInputThread.IsValid())
	{
		return;
	}

	if (!IsUsingInputThread())
	{
		UE_LOGF(LogInputThread, Log, "InputThread not started: input.UseInputThread is 0.");
		return;
	}

	if (!ShouldCreateInputThread())
	{
		return;
	}
	
	UE::InputThread::Private::GInputThreadRunning.store(true, std::memory_order_release);
	UE::InputThread::Private::SetPollMode(EInputThreadPollMode::Polling);
	UE::InputThread::Private::GInputThread = MakeUnique<UE::InputThread::Private::FInputThreadRunnable>();
	UE_LOGF(LogInputThread, Log, "InputThread started. Tick rate: %d Hz (CVar input.Thread.Hz).",
		CVarInputThreadHz.GetValueOnGameThread());
}

void FInputThread::StopThread()
{
	check(IsInGameThread());

	if (!UE::InputThread::Private::GInputThread.IsValid())
	{
		return; // not running
	}
	
	UE::InputThread::Private::GInputThreadRunning.store(false, std::memory_order_release);
	UE_LOGF(LogInputThread, Log, "InputThread stopping.");
	// Other threads also poll devices while the thread runs (the physics step's pre-drain poll); let any pass in flight
	// finish so callers can rebind device handlers once this returns.
	FGenericPlatformInputPump::Get().WaitForOffThreadPolls();
	UE::InputThread::Private::GInputThread.Reset();
	UE::InputThread::Private::SetPollMode(EInputThreadPollMode::Stopped);
	UE::InputThread::Private::GInputThreadPollsPerSecond.store(0, std::memory_order_relaxed);
	UE::InputThread::Private::GWatchdogPollsPerSecond.store(0, std::memory_order_relaxed);
	// Frame times measured before the stop say nothing about the next start.
	UE::InputThread::Private::ResetGameThreadPollTracking();
}

void FInputThread::ReconcileInputPipeline()
{
	check(IsInGameThread());

	const bool bEnabled = IsInputPipelineEnabled();
	const TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication();

	// Require the application as well as the CVar: the thread must only run once the proxy is
	// installed, otherwise an off-thread poll would dispatch device input straight to Slate off
	// the game thread. (The game-thread consumer itself is registered unconditionally by
	// GenericApplication::InitializeInputProcessing from FSlateApplication::Create; here we only
	// toggle the proxy + the thread.)
	if (bEnabled && App)
	{
		// Install the proxy BEFORE spawning the thread so every device is wired to the proxy
		// before the thread starts polling them.
		App->SetInputProxyEnabled(true);
		StartThreadIfWanted();
	}
	else
	{
		// Stop the thread BEFORE removing the proxy so no off-thread poll reads a device handler
		// mid-rebind. The consumer stays registered (its queue just goes quiet).
		StopThread();
		if (App)
		{
			App->SetInputProxyEnabled(false);
		}
	}
}

void FInputThread::OnUseInputThreadChanged(IConsoleVariable* /*Variable*/)
{
	if (!UE::InputThread::Private::GInputSystemInitialized)
	{
		return;
	}

	if (!IsInGameThread())
	{
		UE_LOGF(LogInputThread, Warning, "input.UseInputThread changed off the game thread; pipeline not reconciled this change.");
		return;
	}

	ReconcileInputPipeline();
}

void FInputThread::Startup()
{
	check(IsInGameThread());
	checkf(!UE::InputThread::Private::GInputSystemInitialized,
		TEXT("FInputThread::Startup called twice. Pair every Startup with a Shutdown."));

	UE::InputThread::Private::ApplyCommandLineOverrides();
	UE::InputThread::Private::GInputSystemInitialized = true;
	
	CVarUseInputThread.AsVariable()->SetOnChangedCallback(
		FConsoleVariableDelegate::CreateStatic(&FInputThread::OnUseInputThreadChanged));
	// A paused thread sleeps until woken, so a forced change must wake it to take effect at once.
	CVarInputThreadForcePollState.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
	{
		if (IsInGameThread() && UE::InputThread::Private::GInputThread.IsValid())
		{
			UE_LOGF(LogInputThread, Log, "InputThread poll state forced: %ls (input.Thread.ForcePollState).", LexToString(UE::InputThread::Private::GetForcedPollState()));
			UE::InputThread::Private::GInputThread->TriggerWake();
		}
	}));

	ReconcileInputPipeline();
}

void FInputThread::Shutdown()
{
	check(IsInGameThread());
	
	StopThread();
	if (const TSharedPtr<GenericApplication> App = FGenericPlatformInputPump::Get().GetApplication())
	{
		App->ShutdownInputProcessing();
	}

	UE::InputThread::Private::GInputSystemInitialized = false;
}

bool FInputThread::IsRunning()
{
	return UE::InputThread::Private::GInputThreadRunning.load(std::memory_order_acquire);
}

bool FInputThread::IsInInputThread()
{
	const uint32 InputThreadId = UE::InputThread::Private::GInputThreadId.load(std::memory_order_acquire);
	return InputThreadId != 0 && InputThreadId == FPlatformTLS::GetCurrentThreadId();
}

void FInputThread::AddPollPauseRequest(FName Reason)
{
	using namespace UE::InputThread::Private;
	check(IsInGameThread());
	checkf(!Reason.IsNone(), TEXT("FInputThread::AddPollPauseRequest needs a reason, so the debug state can say who holds the pause"));

	++GPollPauseReasons.FindOrAdd(Reason);
	const int32 Total = GPollPauseRequests.fetch_add(1, std::memory_order_acq_rel) + 1;
	TRACE_COUNTER_SET(InputThreadPauseRequests, Total);

	UE_LOGF(LogInputThread, Log, "InputThread poll pause requested by %ls; %ls (held: %ls).",
		*Reason.ToString(), Total == 1 ? TEXT("polling paused") : TEXT("already paused"), *PollPauseReasonsToString());
}

void FInputThread::RemovePollPauseRequest(FName Reason)
{
	using namespace UE::InputThread::Private;
	check(IsInGameThread());

	int32* Count = GPollPauseReasons.Find(Reason);
	checkf(Count && *Count > 0, TEXT("FInputThread::RemovePollPauseRequest(%s) without a matching AddPollPauseRequest"), *Reason.ToString());
	if (--*Count == 0)
	{
		GPollPauseReasons.Remove(Reason);
	}

	const int32 Total = GPollPauseRequests.fetch_sub(1, std::memory_order_acq_rel) - 1;
	TRACE_COUNTER_SET(InputThreadPauseRequests, Total);

	if (Total == 0)
	{
		UE_LOGF(LogInputThread, Log, "InputThread poll pause released by %ls; polling resumed.", *Reason.ToString());
		if (GInputThread.IsValid())
		{
			GInputThread->TriggerWake();
		}
	}
	else
	{
		UE_LOGF(LogInputThread, Log, "InputThread poll pause released by %ls; still paused (held: %ls).", *Reason.ToString(), *PollPauseReasonsToString());
	}
}

bool FInputThread::IsPollingPaused()
{
	switch (UE::InputThread::Private::GetForcedPollState())
	{
	case EInputThreadForcedPollState::Paused:  return true;
	case EInputThreadForcedPollState::Polling: return false;
	default:                                   return UE::InputThread::Private::GPollPauseRequests.load(std::memory_order_acquire) > 0;
	}
}

FInputThreadDebugState FInputThread::GetDebugState()
{
	using namespace UE::InputThread::Private;
	check(IsInGameThread());

	FInputThreadDebugState State;
	State.bThreadRunning = IsRunning();
	State.bThreadWanted = IsUsingInputThread();
	State.TickHz = CVarInputThreadHz.GetValueOnGameThread();

	State.PollMode = EInputThreadPollMode(GPollMode.load(std::memory_order_relaxed));
	State.ForcedPollState = GetForcedPollState();
	State.bPollingPaused = IsPollingPaused();
	State.PauseRequests.Reserve(GPollPauseReasons.Num());
	for (const TPair<FName, int32>& Reason : GPollPauseReasons)
	{
		State.PauseRequests.Add({ Reason.Key, Reason.Value });
	}

	State.PauseAtGameThreadHz = GetPauseThresholdHz(&State.bPauseThresholdFromTickHz);
	State.ResumeBelowGameThreadHz = FMath::RoundToInt32(State.PauseAtGameThreadHz * FFrameRatePollPausePolicy::ResumeFraction);
	const double MedianFrameSeconds = GFrameRatePollPause.GetMedianFrameSeconds();
	State.GameThreadMedianHz = MedianFrameSeconds > 0.0 ? 1.0 / MedianFrameSeconds : 0.0;

	const double NowSeconds = FPlatformTime::Seconds();
	const double LastGameThreadPoll = GLastGameThreadPollSeconds.load(std::memory_order_relaxed);
	const double LastInputThreadPoll = GLastInputThreadPollSeconds.load(std::memory_order_relaxed);
	State.LastGameThreadPollAgeSeconds = LastGameThreadPoll > 0.0 ? NowSeconds - LastGameThreadPoll : -1.0;
	State.LastInputThreadPollAgeSeconds = LastInputThreadPoll > 0.0 ? NowSeconds - LastInputThreadPoll : -1.0;
	State.InputThreadPollsPerSecond = GInputThreadPollsPerSecond.load(std::memory_order_relaxed);
	State.WatchdogPollsPerSecond = GWatchdogPollsPerSecond.load(std::memory_order_relaxed);

	State.bHitchWatchdogEnabled = CVarInputThreadHitchWatchdog.GetValueOnGameThread();
	State.HitchWatchdogGraceSeconds = GetGameThreadStallSeconds(GGameThreadFrameSeconds.load(std::memory_order_relaxed), 1.0 / FMath::Max(1, State.TickHz));
	return State;
}

FString FInputThreadDebugState::ToString() const
{
	TStringBuilder<512> Builder;
	if (bThreadRunning)
	{
		Builder.Appendf(TEXT("InputThread running at %d Hz, %s"), TickHz, LexToString(PollMode));
	}
	else
	{
		Builder.Appendf(TEXT("InputThread stopped (%s)"), bThreadWanted ? TEXT("input.UseInputThread is on but this process does not allow the thread") : TEXT("input.UseInputThread 0"));
	}

	Builder.Appendf(TEXT("; polling %s"), bPollingPaused ? TEXT("paused") : TEXT("not paused"));
	if (ForcedPollState != EInputThreadForcedPollState::None)
	{
		Builder.Appendf(TEXT(" (FORCED %s by input.Thread.ForcePollState)"), LexToString(ForcedPollState));
	}
	Builder.Appendf(TEXT("; %d pause request(s)"), PauseRequests.Num());
	if (!PauseRequests.IsEmpty())
	{
		Builder << TEXT(": ");
		for (int32 Index = 0; Index < PauseRequests.Num(); ++Index)
		{
			if (Index > 0)
			{
				Builder << TEXT(", ");
			}
			Builder << PauseRequests[Index].Reason;
			if (PauseRequests[Index].Count > 1)
			{
				Builder << TEXT(" x") << PauseRequests[Index].Count;
			}
		}
	}

	if (PauseAtGameThreadHz > 0)
	{
		Builder.Appendf(TEXT("; game thread %.1f Hz median, pauses at %d Hz (%s), resumes below %d Hz"),
			GameThreadMedianHz, PauseAtGameThreadHz, bPauseThresholdFromTickHz ? TEXT("input.Thread.Hz - 1") : TEXT("input.Thread.PauseAtGameThreadHz"), ResumeBelowGameThreadHz);
	}
	else
	{
		Builder.Appendf(TEXT("; game thread %.1f Hz median, frame-rate pause off"), GameThreadMedianHz);
	}

	Builder.Appendf(TEXT("; last game thread poll %.1f ms ago, last input thread poll %.1f ms ago; input thread polls/s %d (watchdog %d); hitch watchdog %s, grace %.1f ms"),
		LastGameThreadPollAgeSeconds * 1000.0, LastInputThreadPollAgeSeconds * 1000.0, InputThreadPollsPerSecond, WatchdogPollsPerSecond,
		bHitchWatchdogEnabled ? TEXT("on") : TEXT("off"), HitchWatchdogGraceSeconds * 1000.0);
	return Builder.ToString();
}

const TCHAR* LexToString(EInputThreadPollMode Mode)
{
	switch (Mode)
	{
	case EInputThreadPollMode::Stopped:         return TEXT("Stopped");
	case EInputThreadPollMode::Polling:         return TEXT("Polling");
	case EInputThreadPollMode::Paused:          return TEXT("Paused");
	case EInputThreadPollMode::WatchdogPolling: return TEXT("WatchdogPolling");
	default:                                    return TEXT("Unknown");
	}
}

const TCHAR* LexToString(EInputThreadForcedPollState State)
{
	switch (State)
	{
	case EInputThreadForcedPollState::None:    return TEXT("None");
	case EInputThreadForcedPollState::Paused:  return TEXT("Paused");
	case EInputThreadForcedPollState::Polling: return TEXT("Polling");
	default:                                   return TEXT("Unknown");
	}
}

static FAutoConsoleCommandWithOutputDevice GInputThreadDumpStateCommand(
	TEXT("input.Thread.DumpState"),
	TEXT("Logs the input thread's state: whether it runs, whether and why its polling is paused, the game thread's frame rate against the pause threshold, and the poll rates."),
	FConsoleCommandWithOutputDeviceDelegate::CreateLambda([](FOutputDevice& Ar)
	{
		if (!IsInGameThread())
		{
			Ar.Logf(TEXT("input.Thread.DumpState must run on the game thread."));
			return;
		}
		const FString State = FInputThread::GetDebugState().ToString();
		Ar.Logf(TEXT("%s"), *State);
		UE_LOGF(LogInputThread, Display, "%ls", *State);
	}));

FInputThread::FScopedSuspend::FScopedSuspend()
{
	check(IsInGameThread());

	// Remember whether the thread was running so we restore exactly that state on destruction.
	// If it was, stop+join it now so the caller can mutate device message handlers with no
	// off-thread poll in flight.
	bWasRunning = UE::InputThread::Private::GInputThread.IsValid();
	if (bWasRunning)
	{
		FInputThread::StopThread();
	}
}

FInputThread::FScopedSuspend::~FScopedSuspend()
{
	check(IsInGameThread());

	if (bWasRunning)
	{
		FInputThread::ReconcileInputPipeline();
	}
}
