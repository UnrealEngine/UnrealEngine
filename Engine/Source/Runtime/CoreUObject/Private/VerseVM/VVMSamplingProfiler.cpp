// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMSamplingProfiler.h"
#include "VVMInterpreterProfiler.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Fork.h"
#include "Misc/MonotonicTime.h"
#include "Misc/PathViews.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "VerseVM/Inline/VVMContextImplInline.h"
#include "VerseVM/VVMBytecodesAndCaptures.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMNativeProcedure.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMSamplingProfilerSettings.h"
#include "VerseVM/VVMUniqueString.h"

#include "Trace/Detail/Channel.h"
#include "Trace/Trace.inl"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_LINUX
#include <errno.h>
#include <sys/prctl.h>
#endif

namespace Verse
{
COREUOBJECT_API extern FOpErr StopInterpreterSentry;

class AUTORTFM_DISABLE FVerseChannel : public UE::Trace::FChannel
{
public:
#if UE_TRACE_MINIMAL_ENABLED
	virtual bool OnToggle(bool bRequestedState,
		const TCHAR** OutReason) override
	{
		// A disable request never needs a sampler created; the startup channel
		// sweep disables all channels before any trace exists.
		if (!bRequestedState)
		{
			return true;
		}
		FSamplingProfiler* Sampler = GetSamplingProfiler();
		if (!Sampler)
		{
			Sampler = new FSamplingProfiler();
			SetSamplingProfiler(Sampler);
			UE_LOGF(LogVerseVM, Log, "Created Verse sampling profiler");
		}
		return true;
	}

	virtual void OnToggled(bool bNewState) override
	{
		FSamplingProfiler* Sampler = GetSamplingProfiler();
		if (Sampler == nullptr)
		{
			return;
		}

		if (bNewState)
		{
			const FSamplingProfilerSettings Settings = GetEffectiveSamplingProfilerSettings();
			UE_LOGF(LogVerseVM, Log, "Starting Verse sampling profiler: %u us interval, precise timing %ls",
				Settings.IntervalMicroseconds, Settings.bPreciseTiming ? TEXT("on") : TEXT("off"));
			Sampler->Start();
		}
		else
		{
			UE_LOGF(LogVerseVM, Log, "Pausing Verse sampling profiler");
			Sampler->Pause();
		}
	}
#endif // UE_TRACE_MINIMAL_ENABLED
};

UE_TRACE_MINIMAL_CHANNEL_CUSTOM_DEFINE(VerseChannel, FVerseChannel,
	"Verse sampling profiler", false);

AUTORTFM_DISABLE static bool IsVerseTraceEnabled()
{
#if UE_TRACE_MINIMAL_ENABLED
	return UE_TRACE_MINIMAL_CHANNELEXPR_IS_ENABLED(VerseChannel);
#else
	return false;
#endif
}

// One per traced id, sent again on each new connection. An id stands for a name, file and definition line, so a function and
// its closures have separate ids. FilePath (see FSamplingProfiler::GetTracedFilePath) and Line are empty and 0 for native
// functions, compiler-generated procedures and procedures without a definition line.
UE_TRACE_MINIMAL_EVENT_BEGIN(Verse, DeclareString)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Id)
UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Name)
UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, FilePath)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Line)
UE_TRACE_MINIMAL_EVENT_END()

// RunningSince: when the sampled context last entered the VM from the top level, in cycles. SleepGap: how long the
// Sampling thread slept before requesting the sample, in cycles; 0 if it wasn't requested.
UE_TRACE_MINIMAL_EVENT_BEGIN(Verse, BytecodeSample)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, BytecodeOffset)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Line)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, RunningSince)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, SleepGap)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32[], Callstack)
UE_TRACE_MINIMAL_EVENT_END()

// Line: of the call into the native function, when known. RunningSince and SleepGap: as for BytecodeSample.
UE_TRACE_MINIMAL_EVENT_BEGIN(Verse, NativeSample)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, BytecodeOffset)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Line)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, RunningSince)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, SleepGap)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32[], Callstack)
UE_TRACE_MINIMAL_EVENT_END()

// The settings of the samples traced from Cycles on, which is the Cycles of the first of them. IntervalMicroseconds is
// the mean time between requests before jitter, JitterPercent the uniform jitter either side of it, and PreciseTiming is 1
// when the Sampling thread spins to each deadline.
UE_TRACE_MINIMAL_EVENT_BEGIN(Verse, SamplerSettings)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, IntervalMicroseconds)
UE_TRACE_MINIMAL_EVENT_FIELD(uint8, JitterPercent)
UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PreciseTiming)
UE_TRACE_MINIMAL_EVENT_END()

static constexpr uint32 MaxSamplingJitterPercent = 50;

static uint32 GetSettingValue(const TAutoConsoleVariable<int32>& Variable)
{
	return uint32(FMath::Max(Variable.GetValueOnAnyThread(), 0));
}

void SetSamplingProfilerSettings(const FSamplingProfilerSettings& Settings)
{
	check(IsInGameThread());
	const uint32 IntervalMicroseconds = FMath::Clamp(Settings.IntervalMicroseconds, SamplingProfilerMinIntervalMicroseconds, SamplingProfilerMaxIntervalMicroseconds);
	CVarSamplingProfilerIntervalUs->Set(int32(IntervalMicroseconds), ECVF_SetByCode);
	CVarSamplingProfilerPreciseTiming->Set(Settings.bPreciseTiming, ECVF_SetByCode);
}

FSamplingProfilerLimits GetSamplingProfilerLimits()
{
	FSamplingProfilerLimits Limits;
	Limits.MinIntervalMicroseconds = FMath::Clamp(
		GetSettingValue(CVarSamplingProfilerMinIntervalUs),
		SamplingProfilerMinIntervalMicroseconds,
		SamplingProfilerMaxIntervalMicroseconds);
	Limits.bAllowPreciseTiming = CVarSamplingProfilerAllowPreciseTiming.GetValueOnAnyThread();
	return Limits;
}

FSamplingProfilerSettings GetEffectiveSamplingProfilerSettings()
{
	const FSamplingProfilerLimits Limits = GetSamplingProfilerLimits();

	FSamplingProfilerSettings Settings;
	Settings.IntervalMicroseconds = FMath::Clamp(
		GetSettingValue(CVarSamplingProfilerIntervalUs),
		Limits.MinIntervalMicroseconds,
		SamplingProfilerMaxIntervalMicroseconds);
	Settings.bPreciseTiming = CVarSamplingProfilerPreciseTiming.GetValueOnAnyThread() && Limits.bAllowPreciseTiming;
	return Settings;
}

uint32 SelectJitteredSamplingIntervalMicroseconds(uint32 IntervalMicroseconds, uint32 JitterPercent, FRandomStream& Stream)
{
	const double Spread = double(FMath::Min(JitterPercent, 100u)) / 100.0;
	const double Scale = Stream.FRandRange(1.0 - Spread, 1.0 + Spread);
	return FMath::Max(uint32(FMath::RoundToInt64(double(IntervalMicroseconds) * Scale)), 1u);
}

uint64 ComputeNextSampleDeadline(uint64 PreviousDeadline, uint64 Now, uint64 IntervalCycles)
{
	const uint64 NextDeadline = PreviousDeadline + IntervalCycles;
	return NextDeadline > Now ? NextDeadline : Now + IntervalCycles;
}

AUTORTFM_DISABLE static uint32 GetSamplingJitterPercent()
{
	return FMath::Min(GetSettingValue(CVarSamplingProfilerIntervalJitterPercent), MaxSamplingJitterPercent);
}

AUTORTFM_DISABLE static uint64 MicrosecondsToCycles(uint64 Microseconds)
{
	return uint64(FMath::RoundToInt64(double(Microseconds) * 1e-6 / FPlatformTime::GetSecondsPerCycle64()));
}

// The sleep is traced as a 32-bit cycle count, saturated: that covers seconds even with a 1 GHz clock.
AUTORTFM_DISABLE static uint32 SaturateCycles(uint64 Cycles)
{
	return static_cast<uint32>(FMath::Min<uint64>(Cycles, MAX_uint32));
}

// The computation watchdog's start time, FPlatformTime::Seconds() when the context last entered the VM from the top
// level, as a Cycles64() time no later than Cycles.
AUTORTFM_DISABLE static uint64 GetRunningSinceCycles(const std::atomic<double>& WatchdogStartTime, uint64 Cycles)
{
	const double StartSeconds = WatchdogStartTime.load(std::memory_order_relaxed);
	if (StartSeconds == 0.0)
	{
		return Cycles;
	}

	// StartSeconds comes from FPlatformTime::Seconds(); remove its platform offset and round to the nearest cycle.
	const double StartSecondsNoOffset = FMath::Max(StartSeconds - FPlatformTime::GetSecondsTimeOffset(), 0.0);
	const uint64 StartCycles = static_cast<uint64>(StartSecondsNoOffset / FPlatformTime::GetSecondsPerCycle64() + 0.5);
	return FMath::Min(StartCycles, Cycles);
}

// The trace channel toggle can set this at runtime while VM threads read it.
// The lock is cheap enough because the interpreter only reads it on the handshake slow path.
static FSamplingProfiler* GSamplingProfiler = nullptr;
static UE::FMutex GSamplingProfilerMutex;

FSamplingProfiler* GetSamplingProfiler()
{
	UE::TUniqueLock Lock(GSamplingProfilerMutex);
	return GSamplingProfiler;
}

FSamplingProfiler* GetRunningSamplingProfiler()
{
	FSamplingProfiler* SamplingProfiler = GetSamplingProfiler();
	return SamplingProfiler && SamplingProfiler->bIsRunning ? SamplingProfiler : nullptr;
}

void SetSamplingProfiler(FSamplingProfiler* SamplingProfiler)
{
	V_DIE_UNLESS(SamplingProfiler);
	UE::TUniqueLock Lock(GSamplingProfilerMutex);
	V_DIE_IF(GSamplingProfiler);
	GSamplingProfiler = SamplingProfiler;
}

#if UE_TRACE_MINIMAL_ENABLED
AUTORTFM_DISABLE static void StopSamplerForEndedTrace()
{
	FSamplingProfiler* Sampler = GetSamplingProfiler();
	if (Sampler == nullptr)
	{
		return;
	}

	UE_LOGF(LogVerseVM, Log, "Trace ended, stopping Verse sampling profiler");
	Sampler->Stop();
}

AUTORTFM_DISABLE static void HandleTraceStopped(FTraceAuxiliary::EConnectionType, const FString&)
{
	StopSamplerForEndedTrace();
}

AUTORTFM_DISABLE static void HandleTraceConnected()
{
	FSamplingProfiler* Sampler = GetSamplingProfiler();
	if (Sampler == nullptr)
	{
		return;
	}

	Sampler->RedeclareTracedProcedures();
}

AUTORTFM_DISABLE static void HandleTraceStarted(FTraceAuxiliary::EConnectionType, const FString&)
{
	// Requesting a channel state it already has does not call OnToggled, so a trace that ended
	// without the channel being cycled off would otherwise never restart the sampler.
	if (!UE_TRACE_MINIMAL_CHANNELEXPR_IS_ENABLED(VerseChannel))
	{
		return;
	}

	FSamplingProfiler* Sampler = GetSamplingProfiler();
	if (Sampler == nullptr)
	{
		return;
	}

	const FSamplingProfilerSettings Settings = GetEffectiveSamplingProfilerSettings();
	UE_LOGF(LogVerseVM, Log, "Trace started, starting Verse sampling profiler: %u us interval, precise timing %ls",
		Settings.IntervalMicroseconds, Settings.bPreciseTiming ? TEXT("on") : TEXT("off"));
	Sampler->Start();
}
#endif // UE_TRACE_MINIMAL_ENABLED

// ***** Processor *****
void FSamplingProfiler::FProcessor::Start(FSamplingProfiler* InProfiler)
{
	Profiler = InProfiler;
	Thread = TUniquePtr<FRunnableThread>(FForkProcessHelper::CreateForkableThread(
		this, TEXT("Verse VM Sampling Profiler (Processor)")));
}

uint32 FSamplingProfiler::FProcessor::Run()
{
	while (true)
	{
		UE::FEventCountToken Token = Profiler->WaitEvent.PrepareWait();
		if (Profiler->bStopRequested)
		{
			return 0;
		}

		if (Profiler->bPauseRequested)
		{
			Profiler->WaitEvent.Wait(Token);
			continue;
		}

		// Wait 100ms between processing to hopefully batch up some samples
		FPlatformProcess::Sleep(100.0f / 1000.0f);

		Profiler->ProcessSamples();
	}
}

// ***** Sampler *****
FSamplingProfiler::FSamplingProfiler()
{
#if UE_TRACE_MINIMAL_ENABLED
	// OnTraceStopped does not fire when TraceLog itself ends the
	// trace, so we need both.
	FTraceAuxiliary::OnTraceStopped.AddStatic(&HandleTraceStopped);
	FTraceAuxiliary::OnClosed.AddStatic(&StopSamplerForEndedTrace);

	// The channel toggle is not a reliable restart hook, so drive the restart off the trace itself.
	FTraceAuxiliary::OnTraceStarted.AddStatic(&HandleTraceStarted);

	// Strings are declared only when first sampled, so every connection (a new trace, a secure peer attaching after
	// the trace started, a snapshot) needs the declarations sent before the samples that refer to them.
	FTraceAuxiliary::OnConnection.AddStatic(&HandleTraceConnected);
#endif // UE_TRACE_MINIMAL_ENABLED

	Start();
}

void FSamplingProfiler::Start()
{
	// Stopping is asynchronous and the previous thread can still be exiting;
	// wait so the restart below sees bThreadExited.
	if (Thread && bStopRequested.load(std::memory_order_acquire))
	{
		Thread->WaitForCompletion();
	}

	if (bThreadExited.exchange(false, std::memory_order_acq_rel))
	{
		Thread.Reset();

		// The processor exits without a final drain, so leftover samples from the
		// ended trace would be emitted into the new one with stale timestamps.
		UE::TUniqueLock SampleLock(SampleMutex);
		Samples.Reset();
	}

	// LastTracedSettings itself stays: a tail can still carry samples that need it re-traced on connection.
	bTraceSettingsWithNextSample.store(true, std::memory_order_relaxed);

	bPauseRequested.store(false, std::memory_order_seq_cst);
	bStopRequested.store(false, std::memory_order_seq_cst);

	if (!Thread)
	{
		// Make forkable as otherwise we don't actually run on UEFN's
		// single-threaded servers
		Thread =
			TUniquePtr<FRunnableThread>(FForkProcessHelper::CreateForkableThread(
				this, TEXT("Verse VM Sampling Profiler (Sampling)")));
	}

	if (IsVerseTraceEnabled() && !Processor.Thread)
	{
		Processor.Start(this);
	}

	// Wakes a thread that was parked by Pause().
	WaitEvent.Notify();
}

void FSamplingProfiler::StopAndWaitForExit()
{
	Stop();
	if (Thread)
	{
		Thread->WaitForCompletion();
		Thread.Reset();
	}
}

static constexpr uint32 ExpectedMaxCallstackDepth = 64;

#if PLATFORM_LINUX
// The kernel may end a thread's timed waits up to its timer slack late, 50 us by default, to batch timer wakeups. Slack
// belongs to each thread, so the Sampling thread sets its own.
class AUTORTFM_DISABLE FSamplingTimerSlack
{
public:
	void Apply()
	{
		const bool bMinimize = CVarSamplingProfilerMinimizeTimerSlack.GetValueOnAnyThread();
		if (bMinimize == bMinimized)
		{
			return;
		}
		bMinimized = bMinimize;

		// 0 restores the thread's default slack rather than removing it.
		if (prctl(PR_SET_TIMERSLACK, bMinimize ? 1UL : 0UL) == 0)
		{
			UE_LOGF(LogVerseVM, Log, "Verse sampling thread timer slack set to %ls.", bMinimize ? TEXT("1 ns") : TEXT("its default"));
		}
		else
		{
			UE_LOGF(LogVerseVM, Warning, "Could not set the Verse sampling thread's timer slack (errno %d).", errno);
		}
	}

private:
	bool bMinimized = false;
};
#endif

AUTORTFM_DISABLE static UE::FMonotonicTimePoint ToMonotonicTime(uint64 TargetCycles, uint64 NowCycles)
{
	return UE::FMonotonicTimePoint::Now() + UE::FMonotonicTimeSpan::FromSeconds(double(TargetCycles - FMath::Min(TargetCycles, NowCycles)) * FPlatformTime::GetSecondsPerCycle64());
}

AUTORTFM_DISABLE static bool IsStopOrPauseRequested(const FSamplingProfiler& Profiler)
{
	return Profiler.bStopRequested.load(std::memory_order_relaxed) || Profiler.bPauseRequested.load(std::memory_order_relaxed);
}

// Sleeps on WaitEvent until UntilCycles. True when a stop or a pause came first, so the caller re-plans instead of
// requesting a sample.
AUTORTFM_DISABLE static bool SleepOnEventUntil(FSamplingProfiler& Profiler, UE::FEventCountToken Token, uint64 UntilCycles)
{
	const uint64 NowCycles = FPlatformTime::Cycles64();
	if (UntilCycles <= NowCycles)
	{
		return false;
	}
	return Profiler.WaitEvent.WaitUntil(Token, ToMonotonicTime(UntilCycles, NowCycles));
}

#if PLATFORM_WINDOWS
// Event waits on Windows wake on the system timer tick, 1 ms at best; a high resolution waitable timer wakes close to its
// due time.
class AUTORTFM_DISABLE FSampleWaitTimer
{
public:
	FSampleWaitTimer()
	{
		Timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
		if (!Timer)
		{
			// Windows before 10 version 1803 rejects the flag. A normal waitable timer would be no finer than the event wait.
			UE_LOGF(LogVerseVM, Warning, "High resolution waitable timers are not available (error %u). Verse sampling requests will wake on the system timer tick.", uint32(GetLastError()));
		}
	}

	~FSampleWaitTimer()
	{
		if (Timer)
		{
			CloseHandle(Timer);
		}
	}

	UE_NONCOPYABLE(FSampleWaitTimer);

	// SleepOnEventUntil on the timer, falling back to the event when the timer can't be used.
	bool SleepUntil(FSamplingProfiler& Profiler, UE::FEventCountToken Token, uint64 UntilCycles)
	{
		const uint64 NowCycles = FPlatformTime::Cycles64();
		if (!Timer || UntilCycles <= NowCycles)
		{
			return SleepOnEventUntil(Profiler, Token, UntilCycles);
		}

		// A negative due time is relative to now, in 100 ns units.
		LARGE_INTEGER DueTime;
		DueTime.QuadPart = -FMath::Max<int64>(1, int64(double(UntilCycles - NowCycles) * FPlatformTime::GetSecondsPerCycle64() * 10'000'000.0));
		if (!SetWaitableTimer(Timer, &DueTime, 0, nullptr, nullptr, false) || WaitForSingleObject(Timer, INFINITE) != WAIT_OBJECT_0)
		{
			return SleepOnEventUntil(Profiler, Token, UntilCycles);
		}

		// The timer can't be interrupted, so a stop or pause during it is only seen now. A wait lasts at most the longest
		// interval plus its jitter, 3 ms.
		return IsStopOrPauseRequested(Profiler);
	}

private:
	HANDLE Timer = nullptr;
};
#endif

// Spins until UntilCycles, keeping the core. True when a stop or a pause came first.
AUTORTFM_DISABLE static bool SpinUntil(const FSamplingProfiler& Profiler, uint64 UntilCycles)
{
	while (FPlatformTime::Cycles64() < UntilCycles)
	{
		if (IsStopOrPauseRequested(Profiler))
		{
			return true;
		}
		// A CPU pause hint that keeps the core. YieldThread would give it to any ready thread.
		FPlatformProcess::Yield();
	}
	return false;
}

uint32 FSamplingProfiler::Run()
{
	// The Verse channel can be enabled before the VM heap exists (e.g. an early Insights connection),
	// which would start this thread before FContextImpl can allocate.
	while (!FHeap::IsInitialized())
	{
		if (bStopRequested)
		{
			return 0;
		}
		FPlatformProcess::Sleep(1.0f / 1000.0f);
	}

	FIOContext::Create([this](FIOContext Context) {
		FRandomStream JitterStream(static_cast<int32>(FPlatformTime::Cycles()));
#if PLATFORM_WINDOWS
		FSampleWaitTimer WaitTimer;
#elif PLATFORM_LINUX
		FSamplingTimerSlack TimerSlack;
#endif
		TArray<FContextImpl*> Snapshot;

		// Precise timing spins only while there is Verse to sample: an idle VM is no reason to keep a core busy.
		bool bLastPassFoundVerse = false;

		FSamplingProfilerSettings Settings = GetEffectiveSamplingProfilerSettings();
		uint32 JitterPercent = GetSamplingJitterPercent();
		auto SelectJitteredIntervalCycles = [&JitterStream, &Settings, &JitterPercent]() {
			return MicrosecondsToCycles(SelectJitteredSamplingIntervalMicroseconds(Settings.IntervalMicroseconds, JitterPercent, JitterStream));
		};

		// When the last pass ended, or the thread started or resumed: the start of the next request's sleep gap.
		uint64 WaitStartCycles = FPlatformTime::Cycles64();
		uint64 DeadlineCycles = ComputeNextSampleDeadline(WaitStartCycles, WaitStartCycles, SelectJitteredIntervalCycles());

		bIsRunning = true;
		while (true)
		{
			UE::FEventCountToken Token = WaitEvent.PrepareWait();
			if (bStopRequested)
			{
				break;
			}

			if (bPauseRequested)
			{
				bIsRunning = false;
				WaitEvent.Wait(Token);
				bIsRunning = true;

				// Measured from before the pause, the first sample after it would stand for the whole pause.
				WaitStartCycles = FPlatformTime::Cycles64();
				DeadlineCycles = ComputeNextSampleDeadline(WaitStartCycles, WaitStartCycles, SelectJitteredIntervalCycles());
				continue;
			}

#if PLATFORM_LINUX
			TimerSlack.Apply();
#endif

			const FSamplingProfilerSettings NewSettings = GetEffectiveSamplingProfilerSettings();
			const uint32 NewJitterPercent = GetSamplingJitterPercent();
			if (NewSettings != Settings || NewJitterPercent != JitterPercent)
			{
				Settings = NewSettings;
				JitterPercent = NewJitterPercent;
				DeadlineCycles = ComputeNextSampleDeadline(WaitStartCycles, FPlatformTime::Cycles64(), SelectJitteredIntervalCycles());
			}

			// Sleep to the deadline, or with precise timing sleep to the start of its spin window and spin the rest.
			const bool bSpin = Settings.bPreciseTiming && bLastPassFoundVerse;
			const uint64 SpinCycles = bSpin ? FMath::Min(MicrosecondsToCycles(GetSettingValue(CVarSamplingProfilerSpinWindowUs)), DeadlineCycles) : 0;
#if PLATFORM_WINDOWS
			const bool bSleepInterrupted = WaitTimer.SleepUntil(*this, Token, DeadlineCycles - SpinCycles);
#else
			const bool bSleepInterrupted = SleepOnEventUntil(*this, Token, DeadlineCycles - SpinCycles);
#endif
			if (bSleepInterrupted)
			{
				continue;
			}
			if (bSpin && SpinUntil(*this, DeadlineCycles))
			{
				continue;
			}

			// Only the wait: a wait below for a context that had left the VM isn't time it ran Verse unsampled.
			const uint32 SleepCycles = FMath::Max(SaturateCycles(FPlatformTime::Cycles64() - WaitStartCycles), 1u);

			VVM_PROFILE_SAMPLE();
			bLastPassFoundVerse = false;
			if (IsVerseTraceEnabled())
			{
				Snapshot.Reset();
				{
					UE::TUniqueLock Lock(FContextImpl::LiveAndFreeContextsMutex);
					for (FContextImpl* Impl : *FContextImpl::LiveContexts)
					{
						Snapshot.Add(Impl);
					}
				}

				const FSampledSettings RequestSettings{
					.IntervalMicroseconds = Settings.IntervalMicroseconds,
					.JitterPercent = uint8(JitterPercent),
					.bPreciseTiming = Settings.bPreciseTiming,
				};
				for (FContextImpl* Impl : Snapshot)
				{
					if (Impl->NativeFrame() != nullptr)
					{
						bLastPassFoundVerse = true;

						// TODO: This samples each context... but blocks on handshake which
						// lowers our sampling rate per context We really need to request all
						// handshakes at once and then wait for them but we need to be careful
						// not to lock around 'HandshakeMutex'
						{
							UE::TUniqueLock Lock(SampleMutex);
							NextSampleCallstackBuffer.Reserve(ExpectedMaxCallstackDepth);
						}
						SampleRequestSettings.store(RequestSettings.Pack(), std::memory_order_seq_cst);
						SampleRequestSleepCycles.store(SleepCycles, std::memory_order_seq_cst);
						FRunningContext LiveContext(Impl, EIsInHandshake::No);
						Context.PairHandshake(LiveContext, [](FHandshakeContext HandshakeContext) {});
					}
				}
			}

			WaitStartCycles = FPlatformTime::Cycles64();
			DeadlineCycles = ComputeNextSampleDeadline(DeadlineCycles, WaitStartCycles, SelectJitteredIntervalCycles());
		}
		bIsRunning = false;
	});
	return 0;
}

void FSamplingProfiler::Exit()
{
	// Wait for the processor thread to finish
	if (Processor.Thread)
	{
		Processor.Thread->WaitForCompletion();
		Processor.Thread = nullptr;
	}

	// The processor was the only writer, so this is the last point the table can change. A tail or
	// snapshot can still hold samples that reference the current ids, so keep them while one exists.
	// The id counter keeps counting so a re-issued id can never collide with one still in flight.
	if (!UE::Trace::IsTailing())
	{
		UE::TUniqueLock Lock(ProcessingMutex);
		UE_LOGF(LogVerseVM, Log, "Sampler stopped, dropping %d traced procedure declarations", TracedProcedureIds.Num());
		TracedProcedureIds.Reset();
		LastTracedSettings.Reset();
	}

	bThreadExited.store(true, std::memory_order_release);
}

namespace
{
// The innermost Verse frame of a sampled stack that isn't compiler-generated, to take the sample's line from. For a native
// on top, that's its call site.
struct FLineFrame
{
	VProcedure* Procedure = nullptr;
	FOp* PC = nullptr;
};
} // namespace

// Procedures without a definition line get no file: their FilePath may be a name.
AUTORTFM_DISABLE static FTracedProcedureKey GetTracedProcedureKey(VProcedure& Procedure)
{
	VUniqueString* FilePath = Procedure.FilePath.Get();
	if (Procedure.DefinitionLine == 0 || !FilePath || FilePath->AsStringView().IsEmpty())
	{
		return FTracedProcedureKey{Procedure.Name.Get(), nullptr, 0};
	}
	return FTracedProcedureKey{Procedure.Name.Get(), FilePath, Procedure.DefinitionLine};
}

AUTORTFM_DISABLE static TArray<FSampledCallee> CollectCallstack(FSamplingProfiler& Profiler, FRunningContext Context, FLineFrame& OutLineFrame)
{
	TArray<FSampledCallee> Callstack;
	{
		UE::TUniqueLock Lock(Profiler.SampleMutex);
		Callstack = MoveTemp(Profiler.NextSampleCallstackBuffer);
	}
	VProcedure* InnermostHidden = nullptr;
	Context.WalkCallstack([&Callstack, &OutLineFrame, &InnermostHidden, Context](VValue Callee, FOp* PC, VFrame* Frame) {
		if (VProcedure* Procedure = Callee.DynamicCast<VProcedure>())
		{
			if (Procedure->Name && !Procedure->Name->AsStringView().IsEmpty())
			{
				if (Procedure->bIsCompilerGenerated)
				{
					if (!InnermostHidden)
					{
						InnermostHidden = Procedure;
					}
				}
				else
				{
					const FTracedProcedureKey Key = GetTracedProcedureKey(*Procedure);
					Callstack.Emplace(Context, Key.Name, Key.FilePath, Key.Line);
					if (!OutLineFrame.Procedure && PC && Procedure->GetOpsBegin() <= PC && PC < Procedure->GetOpsEnd())
					{
						OutLineFrame = FLineFrame{Procedure, PC};
					}
				}
			}
		}
		else if (VNativeProcedure* NativeProcedure = Callee.DynamicCast<VNativeProcedure>())
		{
			if (NativeProcedure->Name && !NativeProcedure->Name->AsStringView().IsEmpty())
			{
				Callstack.Emplace(Context, NativeProcedure->Name.Get(), nullptr, 0u);
			}
		}
		return false;
	});
	if (Callstack.IsEmpty() && InnermostHidden)
	{
		Callstack.Emplace(Context, InnermostHidden->Name.Get(), nullptr, 0u);
	}
	return Callstack;
}

// The procedure of the native frame's caller, with the bytecode offset of its CallerPC in OutBytecodeOffset, or null if
// CallerPC isn't in that procedure.
AUTORTFM_DISABLE static VProcedure* FindNativeCallLine(const FNativeFrame& NativeFrame, uint32& OutBytecodeOffset)
{
	VFrame* CallerFrame = NativeFrame.CallerFrame;
	if (!CallerFrame || !CallerFrame->Procedure)
	{
		return nullptr;
	}
	VProcedure* Procedure = CallerFrame->Procedure.Get();
	const FOp* CallerPC = NativeFrame.CallerPC;
	if (CallerPC < Procedure->GetOpsBegin() || CallerPC >= Procedure->GetOpsEnd())
	{
		return nullptr;
	}
	OutBytecodeOffset = Procedure->BytecodeOffset(*CallerPC);
	return Procedure;
}

void FSamplingProfiler::Sample(FRunningContext Context, uint32 SleepCycles)
{
	if (!IsVerseTraceEnabled())
	{
		return;
	}

	// First: once the request is acknowledged, the Sampling thread can publish the next request's settings.
	const FSampledSettings Settings = FSampledSettings::Unpack(SampleRequestSettings.load(std::memory_order_relaxed));

	FOp* PC = nullptr;
	VFrame* Frame = nullptr;
	VTask* Task = nullptr;
	Context.GetCurrentPC(PC, Frame, Task);
	if (!Frame || PC == &StopInterpreterSentry || Frame == VHeapFrame::GlobalEmptyFrame.Get())
	{
		// Top-level task wrap-up: State.Frame is GlobalEmptyFrame and the only
		// native frame is the EnterVM root with Callee=null, which would produce an
		// empty callstack. Drop the sample.
		return;
	}

	// Before walking the stack, which takes time.
	const uint64 Cycles = FPlatformTime::Cycles64();
	FLineFrame LineFrame;
	TArray<FSampledCallee> Callstack = CollectCallstack(*this, Context, LineFrame);

	// Do not retain Frame; stack frames do not outlive the sample.
	VProcedure* Procedure = Frame->Procedure.Get();
	if (Procedure->bIsCompilerGenerated && LineFrame.Procedure)
	{
		Procedure = LineFrame.Procedure;
		PC = LineFrame.PC;
	}
	const uint32 BytecodeOffset = Procedure->BytecodeOffset(*PC);
	const FLocation* Location = Procedure->GetLocation(BytecodeOffset);

	UE::TUniqueLock Lock(SampleMutex);
	Samples.Add(FSampledFrame{
		.Callstack = MoveTemp(Callstack),
		.BytecodeOffset = BytecodeOffset,
		.Line = Location ? Location->Line : 0u,
		.Cycles = Cycles,
		.RunningSinceCycles = GetRunningSinceCycles(Context.GetImpl()->StartTime, Cycles),
		.SleepCycles = SleepCycles,
		.Settings = Settings,
		.bIsNativeCall = false,
	});
}

void FSamplingProfiler::SampleNativeCall(FRunningContext Context, uint32 SleepCycles, uint64 Cycles)
{
	if (!IsVerseTraceEnabled())
	{
		return;
	}

	// First, as in Sample().
	const FSampledSettings Settings = FSampledSettings::Unpack(SampleRequestSettings.load(std::memory_order_relaxed));

	FLineFrame LineFrame;
	TArray<FSampledCallee> Callstack = CollectCallstack(*this, Context, LineFrame);

	// Do not retain the caller's frame; stack frames do not outlive the sample.
	uint32 LineBytecodeOffset = 0;
	VProcedure* LineProcedure = FindNativeCallLine(*Context.NativeFrame(), LineBytecodeOffset);
	if (LineProcedure && LineProcedure->bIsCompilerGenerated && LineFrame.Procedure)
	{
		// The native's parameter wrapper: the call that counts is the wrapper's call site.
		LineProcedure = LineFrame.Procedure;
		LineBytecodeOffset = LineProcedure->BytecodeOffset(*LineFrame.PC);
	}
	const FLocation* Location = LineProcedure ? LineProcedure->GetLocation(LineBytecodeOffset) : nullptr;

	UE::TUniqueLock Lock(SampleMutex);
	Samples.Add(FSampledFrame{
		.Callstack = MoveTemp(Callstack),
		.BytecodeOffset = LineBytecodeOffset,
		.Line = Location ? Location->Line : 0u,
		.Cycles = Cycles,
		.RunningSinceCycles = GetRunningSinceCycles(Context.GetImpl()->StartTime, Cycles),
		.SleepCycles = SleepCycles,
		.Settings = Settings,
		.bIsNativeCall = true,
	});
}

void FSamplingProfiler::MarkReferencedCells(FMarkStack& MarkStack)
{
	// Prevent GC collecting local copy's VCells in ProcessSamples()
	UE::TUniqueLock ProcessingLock(ProcessingMutex);
	for (const TPair<FTracedProcedureKey, uint32>& Pair : TracedProcedureIds)
	{
		MarkStack.MarkNonNull(Pair.Key.Name);
		MarkStack.Mark(Pair.Key.FilePath);
	}

	UE::TUniqueLock SampleLock(SampleMutex); // Prevent race against Sample()
	for (uint32 Index = 0; Index < Samples.Num(); ++Index)
	{
		Samples[Index].MarkReferencedCells(MarkStack);
	}
}

FString FSamplingProfiler::GetTracedFilePath(FStringView FilePath)
{
	FString Path(FilePath);
	Path.ReplaceCharInline(TEXT('\\'), TEXT('/'));

	bool bLeavesPackageDirectory = !FPathViews::IsRelativePath(Path) || Path.Contains(TEXT(":"));
	if (!bLeavesPackageDirectory)
	{
		FPathViews::IterateComponents(Path, [&bLeavesPackageDirectory](FStringView Component) {
			bLeavesPackageDirectory |= Component.Equals(TEXTVIEW(".."));
		});
	}
	if (bLeavesPackageDirectory)
	{
		return FString(FPathViews::GetCleanFilename(Path));
	}
	return Path;
}

AUTORTFM_DISABLE static FString GetTracedFilePathForKey(const FTracedProcedureKey& Key)
{
	return Key.FilePath ? FSamplingProfiler::GetTracedFilePath(Key.FilePath->AsString()) : FString();
}

AUTORTFM_DISABLE static void DeclareTracedProcedure(const FTracedProcedureKey& Key, uint32 Id, const FString& TracedFilePath)
{
	UE_TRACE_MINIMAL_LOG(Verse, DeclareString, VerseChannel)
		<< DeclareString.Id(Id)
		<< DeclareString.Name(*Key.Name->AsString())
		<< DeclareString.FilePath(*TracedFilePath)
		<< DeclareString.Line(Key.Line);
}

AUTORTFM_DISABLE static void TraceSamplerSettings(const FSampledSettings& Settings, uint64 Cycles)
{
	UE_TRACE_MINIMAL_LOG(Verse, SamplerSettings, VerseChannel)
		<< SamplerSettings.Cycles(Cycles)
		<< SamplerSettings.IntervalMicroseconds(Settings.IntervalMicroseconds)
		<< SamplerSettings.JitterPercent(Settings.JitterPercent)
		<< SamplerSettings.PreciseTiming(uint8(Settings.bPreciseTiming));
}

void FSamplingProfiler::RedeclareTracedProcedures()
{
	UE::TUniqueLock Lock(ProcessingMutex);
	UE_LOGF(LogVerseVM, Log, "Trace connected, re-declaring %d traced procedures and the last sampler settings", TracedProcedureIds.Num());
	TMap<VUniqueString*, FString> TracedFilePaths;
	for (const TPair<FTracedProcedureKey, uint32>& Pair : TracedProcedureIds)
	{
		const FString* TracedFilePath = TracedFilePaths.Find(Pair.Key.FilePath);
		if (!TracedFilePath)
		{
			TracedFilePath = &TracedFilePaths.Add(Pair.Key.FilePath, GetTracedFilePathForKey(Pair.Key));
		}
		DeclareTracedProcedure(Pair.Key, Pair.Value, *TracedFilePath);
	}

	// With its original Cycles: a tail can put samples taken before it ahead of this copy in the new stream.
	if (LastTracedSettings.IsSet())
	{
		TraceSamplerSettings(LastTracedSettings->Settings, LastTracedSettings->Cycles);
	}
}

void FSamplingProfiler::ProcessSamples()
{
	UE::TUniqueLock GCLock(ProcessingMutex);

	// Both keep their allocations, so a high sampling rate doesn't regrow Samples under SampleMutex every batch.
	{
		UE::TUniqueLock Lock(SampleMutex);
		Swap(Samples, ProcessingSamples);
	}

	auto FindOrDeclareId = [this](const FSampledCallee& Callee) -> uint32 {
		const FTracedProcedureKey Key{Callee.Name.Get(), Callee.FilePath.Get(), Callee.Line};
		if (const uint32* Id = TracedProcedureIds.Find(Key))
		{
			return *Id;
		}
		const uint32 Id = ++TracedProcedureIdCounter;
		TracedProcedureIds.Add(Key, Id);
		DeclareTracedProcedure(Key, Id, GetTracedFilePathForKey(Key));
		return Id;
	};

	TArray<uint32> CallstackIds;
	for (uint32 Index = 0; Index < ProcessingSamples.Num(); ++Index)
	{
		FSampledFrame& Sample = ProcessingSamples[Index];

		CallstackIds.Reset(Sample.Callstack.Num());
		for (const FSampledCallee& Callee : Sample.Callstack)
		{
			CallstackIds.Add(FindOrDeclareId(Callee));
		}

		const bool bTraceSettingsAnyway = bTraceSettingsWithNextSample.load(std::memory_order_relaxed)
			&& bTraceSettingsWithNextSample.exchange(false, std::memory_order_relaxed);
		// Only while the channel is on: settings whose event the channel dropped must still be traced once it is back.
		if ((bTraceSettingsAnyway || !LastTracedSettings.IsSet() || LastTracedSettings->Settings != Sample.Settings)
			&& IsVerseTraceEnabled())
		{
			LastTracedSettings = FTracedSamplerSettings{.Settings = Sample.Settings, .Cycles = Sample.Cycles};
			TraceSamplerSettings(Sample.Settings, Sample.Cycles);
		}

		if (Sample.bIsNativeCall)
		{
			UE_TRACE_MINIMAL_LOG(Verse, NativeSample, VerseChannel)
				<< NativeSample.Cycles(Sample.Cycles)
				<< NativeSample.BytecodeOffset(Sample.BytecodeOffset)
				<< NativeSample.Line(Sample.Line)
				<< NativeSample.RunningSince(Sample.RunningSinceCycles)
				<< NativeSample.SleepGap(Sample.SleepCycles)
				<< NativeSample.Callstack(CallstackIds.GetData(), CallstackIds.Num());
		}
		else
		{
			UE_TRACE_MINIMAL_LOG(Verse, BytecodeSample, VerseChannel)
				<< BytecodeSample.Cycles(Sample.Cycles)
				<< BytecodeSample.BytecodeOffset(Sample.BytecodeOffset)
				<< BytecodeSample.Line(Sample.Line)
				<< BytecodeSample.RunningSince(Sample.RunningSinceCycles)
				<< BytecodeSample.SleepGap(Sample.SleepCycles)
				<< BytecodeSample.Callstack(CallstackIds.GetData(),
					   CallstackIds.Num());
		}
	}

	// Before ProcessingMutex is released: GC marks only Samples, so the batch's cells must not outlive this lock. A batch
	// that grew past a normal one (e.g. after the processor stalled) gives its memory back.
	static constexpr int32 MaxKeptSampleCapacity = 16 * 1024;
	if (ProcessingSamples.Max() > MaxKeptSampleCapacity)
	{
		ProcessingSamples.Empty();
	}
	else
	{
		ProcessingSamples.Reset();
	}
}

} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
