// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/InputThread.h"

#include "CoreGlobals.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformAffinity.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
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

namespace UE::InputThread::Private
{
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
			while (!bStopRequested.load(std::memory_order_acquire))
			{
				const double PollStartSeconds = FPlatformTime::Seconds();
				{
					// Scope the poll only (not the wait below) so the InputThread track in Unreal
					// Insights reflects actual work per tick rather than idle time between ticks.
					TRACE_CPUPROFILER_EVENT_SCOPE(FInputThread::Tick);

					// Poll all devices, which will place any input events into the consumer's queues
					FGenericPlatformInputPump::Get().PollAllDevices();
				}

				const double TickSeconds = 1.0 / FMath::Max(1.0, double(CVarInputThreadHz.GetValueOnAnyThread()));
				const double NowSeconds  = FPlatformTime::Seconds();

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
		FRunnableThread*    Thread = nullptr;
		FInputThreadSleeper Sleeper;
		std::atomic<bool>   bStopRequested { false };
		double              NextTickSeconds = 0.0;

		// Only used by the rollback pacing (input.Thread.PreciseTickPacing 0).
		FEventRef           LegacyWakeEvent;
		double              LegacyLastTickSeconds = 0.0;
	};

	static TUniquePtr<FInputThreadRunnable> GInputThread;
	
	static std::atomic<bool> GInputThreadRunning { false };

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
	UE::InputThread::Private::GInputThread.Reset();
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
