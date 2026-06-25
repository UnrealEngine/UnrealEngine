// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlatformWriteMonitorModule.h"
#include "PlatformWriteMonitorProvider.h"
#include "Features/IModularFeatures.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/ThreadSafeBool.h"
#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Stats/Stats.h"
#include "ProfilingDebugging/CsvProfiler.h"

DECLARE_STATS_GROUP(TEXT("PlatformWriteMonitor"), STATGROUP_PlatformWriteMonitor, STATCAT_Advanced);
DECLARE_DWORD_COUNTER_STAT(TEXT("Bytes Written (MiB)"),          STAT_DiskWriteBytesWrittenMiB,    STATGROUP_PlatformWriteMonitor);
DECLARE_DWORD_COUNTER_STAT(TEXT("Budget Remaining (MiB)"),       STAT_DiskWriteBudgetRemainingMiB, STATGROUP_PlatformWriteMonitor);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ops Count"),                    STAT_DiskWriteOpsCount,           STATGROUP_PlatformWriteMonitor);
DECLARE_DWORD_COUNTER_STAT(TEXT("Ops Remaining"),                STAT_DiskWriteOpsRemaining,       STATGROUP_PlatformWriteMonitor);

CSV_DEFINE_CATEGORY(PlatformWriteMonitor, true);
CSV_DEFINE_STAT(PlatformWriteMonitor, BytesWrittenMiB);
CSV_DEFINE_STAT(PlatformWriteMonitor, BudgetRemainingMiB);
CSV_DEFINE_STAT(PlatformWriteMonitor, OpsCount);
CSV_DEFINE_STAT(PlatformWriteMonitor, OpsRemaining);

DEFINE_LOG_CATEGORY_STATIC(LogPlatformWriteMonitor, Log, All);


bool GPlatformWriteMonitorCollectStats = true;
static FAutoConsoleVariableRef CVarPlatformWriteMonitorCollectStats(
	TEXT("PlatformWrite.CollectStats"),
	GPlatformWriteMonitorCollectStats,
	TEXT("Enables automatic collection of CSV and performance stats for disk write monitoring."));


#if !UE_BUILD_SHIPPING
namespace MockWriteMonitor
{
	extern int32 GMockProfile;
	extern IPlatformWriteMonitorProvider* CreateMockProvider();
}
#endif // !UE_BUILD_SHIPPING


class FPlatformWriteMonitorModule : public IPlatformWriteMonitorModule
{
public:
	virtual void StartupModule() override
	{
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FPlatformWriteMonitorModule::OnEndFrame);
#if !UE_BUILD_SHIPPING
		OnScreenMessagesHandle = FCoreDelegates::OnGetOnScreenMessages.AddRaw(this, &FPlatformWriteMonitorModule::OnGetOnScreenMessages);

		// initialise debug mock provider if requested
		int32 ProfileOverride = -1;
		if (FParse::Value(FCommandLine::Get(), TEXT("MockWriteMonitor="), ProfileOverride))
		{
			MockWriteMonitor::GMockProfile = ProfileOverride;
		}
		if (ProfileOverride >= 0 || FParse::Param(FCommandLine::Get(), TEXT("MockWriteMonitor")))
		{
			MockProvider.Reset(MockWriteMonitor::CreateMockProvider());
		}
#endif // !UE_BUILD_SHIPPING
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);

#if !UE_BUILD_SHIPPING
		FCoreDelegates::OnGetOnScreenMessages.Remove(OnScreenMessagesHandle);

		MockProvider.Reset();
#endif // !UE_BUILD_SHIPPING
	}

	virtual IPlatformWriteMonitorProvider* GetProvider() const override
	{
#if !UE_BUILD_SHIPPING
		if (MockProvider.IsValid())
		{
			return MockProvider.Get();
		}
#endif
		if (IModularFeatures::Get().IsModularFeatureAvailable(IPlatformWriteMonitorProvider::GetModularFeatureName()))
		{
			return &IModularFeatures::Get().GetModularFeature<IPlatformWriteMonitorProvider>(IPlatformWriteMonitorProvider::GetModularFeatureName());
		}
		return nullptr;
	}

	virtual const FPlatformWriteInfo& GetLatestWriteInfo() const override
	{
		return CachedStats;
	}

	virtual FSubscriberHandle RegisterWriteSubscriber(const TCHAR* Name, const FSubscriberConfig& Config) override;
	virtual void UnregisterWriteSubscriber(FSubscriberHandle& Handle) override;
	virtual void UpdateDemand(const FSubscriberHandle& Handle, EWriteUrgency Urgency) override;
	virtual FWritePermission TryBeginWrite(const FSubscriberHandle& Handle, uint32 MinBytes, uint32 MaxBytes, uint32 EstimatedOps = 1) override;
	virtual uint32 EndWrite(const FSubscriberHandle& Handle, uint32 ActualBytesWritten, uint32 ActualOps = 1) override;

private:
	void OnEndFrame()
	{
		bRatesDirty = true;

		if (IPlatformWriteMonitorProvider* Provider = GetProvider())
		{
			CachedStats = Provider->GetLatestWriteInfo();

			if (GPlatformWriteMonitorCollectStats)
			{
				if (CachedStats.ByteLimit > 0)
				{
					const uint32 BudgetRemainingMiB = (uint32)(CachedStats.BytesRemaining / (1024 * 1024));
					const uint32 BytesWrittenMiB    = (uint32)(FMath::Max<int64>(0, (int64)CachedStats.ByteLimit - (int64)CachedStats.BytesRemaining) / (1024 * 1024));

					SET_DWORD_STAT(STAT_DiskWriteBytesWrittenMiB,    BytesWrittenMiB);
					SET_DWORD_STAT(STAT_DiskWriteBudgetRemainingMiB, BudgetRemainingMiB);

					CSV_CUSTOM_STAT_DEFINED(BytesWrittenMiB,    (int32)BytesWrittenMiB,    ECsvCustomStatOp::Set);
					CSV_CUSTOM_STAT_DEFINED(BudgetRemainingMiB, (int32)BudgetRemainingMiB, ECsvCustomStatOp::Set);
				}

				if (CachedStats.OpsLimit > 0)
				{
					const uint32 OpsCount = CachedStats.OpsLimit - FMath::Min(CachedStats.OpsRemaining, CachedStats.OpsLimit);

					SET_DWORD_STAT(STAT_DiskWriteOpsCount,     OpsCount);
					SET_DWORD_STAT(STAT_DiskWriteOpsRemaining, CachedStats.OpsRemaining);

					CSV_CUSTOM_STAT_DEFINED(OpsCount,     (int32)OpsCount,                  ECsvCustomStatOp::Set);
					CSV_CUSTOM_STAT_DEFINED(OpsRemaining, (int32)CachedStats.OpsRemaining,  ECsvCustomStatOp::Set);
				}
			}
		}
	}


	FDelegateHandle EndFrameHandle;
	FPlatformWriteInfo CachedStats;


	// ...write throttling support...

	class FWriteSubscriberState
	{
	public:
		const TCHAR*                                   Name                = nullptr;
		IPlatformWriteMonitorModule::FSubscriberConfig Config;
		IPlatformWriteMonitorModule::EWriteUrgency     Urgency             = IPlatformWriteMonitorModule::EWriteUrgency::Normal;
		double                                         WriteRate           = 0.0; // bytes/s; 0 = unconstrained
		double                                         OpsRate             = 0.0; // ops/min; 0 = unconstrained
		int64                                          NextAllowedCycles   = 0;
		int64                                          NextLowDemandCycles = 0;
		uint32                                         LastWrittenBytes    = 0;
		uint32                                         IdleOpsSaveCount    = 0;
		const TCHAR*                                   DelayReasonMsg      = nullptr;
	};

	FCriticalSection SubscribersLock;
	TMap<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>> Subscribers;
	int32 NextSubscriberId = 0;
	bool bRatesDirty = true;

	void RecomputeRates();
	double ComputeWriteIntervalSeconds(const FWriteSubscriberState* State, uint32 Ops, uint32 Bytes) const;
	static double GetUrgencyWeight(EWriteUrgency Urgency);
	static const TCHAR* LexToString(IPlatformWriteMonitorModule::EWriteUrgency Urgency);
	static double GetCappedDeltaTime();
	static uint32 GetMaxWaitMs();
	static uint32 GetMinWaitMs();


	// ... debugging support ...

#if !UE_BUILD_SHIPPING
public:
	void ToggleInfoDisplay();
	void ToggleSubscriberDisplay();
	void StartDebugTest(int32 NumWrites, float MiBPerWrite, float SecondsPerWrite);

private:
	void OnGetOnScreenMessages(FCoreDelegates::FSeverityMessageMap& OutMessages);

	FDelegateHandle OnScreenMessagesHandle;
	FThreadSafeBool bTestRunning{false};
	bool            bShowInfoLines{false};
	bool            bShowSubscriberLines{false};
	TUniquePtr<IPlatformWriteMonitorProvider> MockProvider;
#endif // !UE_BUILD_SHIPPING
};








IPlatformWriteMonitorModule::FSubscriberHandle FPlatformWriteMonitorModule::RegisterWriteSubscriber(
	const TCHAR* Name,
	const FSubscriberConfig& Config)
{
	TSharedPtr<FWriteSubscriberState> State = MakeShared<FWriteSubscriberState>();
	State->Name   = Name;
	State->Config = Config;

	FScopeLock Lock(&SubscribersLock);
	const int32 Handle = ++NextSubscriberId;
	Subscribers.Add(Handle, MoveTemp(State));
	bRatesDirty = true;

	UE_LOGF(LogPlatformWriteMonitor, Log, "RegisterWriteSubscriber: %ls (WriteBias=%.2f)", Name, Config.WriteBias);
	return Handle;
}


void FPlatformWriteMonitorModule::UnregisterWriteSubscriber(FSubscriberHandle& Handle)
{
	FScopeLock Lock(&SubscribersLock);
	if (Subscribers.Remove(Handle) > 0)
	{
		bRatesDirty = true;
	}
	Handle = InvalidSubscriberHandle;
}


void FPlatformWriteMonitorModule::UpdateDemand(const FSubscriberHandle& Handle, EWriteUrgency Urgency)
{
	FScopeLock Lock(&SubscribersLock);
	TSharedPtr<FWriteSubscriberState>* StatePtr = Subscribers.Find(Handle);
	if (!StatePtr)
	{
		return;
	}
	FWriteSubscriberState* State = StatePtr->Get();
	if (State->Urgency != Urgency)
	{
		State->Urgency = Urgency;
		bRatesDirty = true;
		if (Urgency != EWriteUrgency::Idle)
		{
			State->IdleOpsSaveCount = 0;
		}
	}
}


double FPlatformWriteMonitorModule::GetUrgencyWeight(EWriteUrgency Urgency)
{
	switch (Urgency)
	{
		case EWriteUrgency::Idle:  return 0.1;
		case EWriteUrgency::Burst: return 1.0;
		default:                   return 0.5;  // Normal
	}
}


const TCHAR* FPlatformWriteMonitorModule::LexToString(IPlatformWriteMonitorModule::EWriteUrgency Urgency)
{
	switch (Urgency)
	{
		case IPlatformWriteMonitorModule::EWriteUrgency::Idle:  return TEXT("Idle");
		case IPlatformWriteMonitorModule::EWriteUrgency::Burst: return TEXT("Burst");
		default:                                                return TEXT("Normal");
	}
}


double FPlatformWriteMonitorModule::ComputeWriteIntervalSeconds(const FWriteSubscriberState* State, uint32 Ops, uint32 Bytes) const
{
	// Interval between writes: takes Max of the ops-rate and byte-rate intervals so both limits are honored on platforms where both apply.
	double WriteIntervalSeconds = GetCappedDeltaTime();
	if (CachedStats.OpsLimit > 0 && State->OpsRate > 0.0 && Ops > 0)
	{
		WriteIntervalSeconds = FMath::Max(WriteIntervalSeconds, (60.0 / State->OpsRate) * double(Ops));
	}
	if (State->WriteRate > 0.0 && Bytes > 0 && Bytes != MAX_uint32)
	{
		WriteIntervalSeconds = FMath::Max(WriteIntervalSeconds, double(Bytes) / State->WriteRate);
	}
	return WriteIntervalSeconds;
}


double FPlatformWriteMonitorModule::GetCappedDeltaTime()
{
	return FMath::Min(FApp::GetDeltaTime(), 1.0 / 15.0); // max delta 15fps to avoid large ticks
}


uint32 FPlatformWriteMonitorModule::GetMaxWaitMs()
{
	// @todo: need to add some sort of 'cool-off' time in FPlatformWriteInfo as it is likely to be platform-specific
	return 5000u;
}


uint32 FPlatformWriteMonitorModule::GetMinWaitMs()
{
	return 1u;
}


void FPlatformWriteMonitorModule::RecomputeRates()
{
	if (!bRatesDirty)
	{
		return;
	}
	bRatesDirty = false;

	const FPlatformWriteInfo& Info = CachedStats;

	// early out if there is no budget info from platform or no subscribers need to write
	if (Info.AdvisedWriteRate == 0 || Info.AdvisedWriteRate == MAX_uint64 || Subscribers.IsEmpty())
	{
		for (TPair<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>>& Pair : Subscribers)
		{
			FWriteSubscriberState* Subscriber = Pair.Value.Get();
			Subscriber->WriteRate = double(MAX_int32);
			Subscriber->OpsRate   = double(Info.AdvisedOpsRate);
		}
		return;
	}

	// on ops-limited platforms, Idle subscribers yield their entire share to busier subscribers
	const bool bOpsLimited = Info.OpsLimit > 0;

	// compute weighted total
	double WeightedTotal = 0.0;
	for (const TPair<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>>& Pair : Subscribers)
	{
		const FWriteSubscriberState* Subscriber = Pair.Value.Get();
		const bool bYielding = bOpsLimited && Subscriber->Urgency == IPlatformWriteMonitorModule::EWriteUrgency::Idle;
		WeightedTotal += Subscriber->Config.WriteBias * (bYielding ? 0.0 : GetUrgencyWeight(Subscriber->Urgency));
	}

	if (WeightedTotal == 0.0)
	{
		for (TPair<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>>& Pair : Subscribers)
		{
			FWriteSubscriberState* Subscriber = Pair.Value.Get();
			Subscriber->WriteRate = double(MAX_int32);
			Subscriber->OpsRate   = double(Info.AdvisedOpsRate);
		}
		return;
	}

	for (TPair<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>>& Pair : Subscribers)
	{
		FWriteSubscriberState* Subscriber = Pair.Value.Get();
		const bool bYielding = bOpsLimited && Subscriber->Urgency == IPlatformWriteMonitorModule::EWriteUrgency::Idle;
		const double Fraction = (Subscriber->Config.WriteBias * (bYielding ? 0.0 : GetUrgencyWeight(Subscriber->Urgency))) / WeightedTotal;

		Subscriber->WriteRate = double(Info.AdvisedWriteRate) * Fraction;
		// ops floor: each subscriber retains at least its WriteBias share of ops even when outcompeted
		Subscriber->OpsRate   = double(Info.AdvisedOpsRate) * FMath::Max(Subscriber->Config.WriteBias, Fraction);

		// burst: subscriber is eligible for MaxWriteRate headroom above AdvisedWriteRate
		if (Subscriber->Urgency == IPlatformWriteMonitorModule::EWriteUrgency::Burst
			&& Info.MaxWriteRate > Info.AdvisedWriteRate
			&& Info.MaxWriteRate != MAX_uint64)
		{
			Subscriber->WriteRate += double(Info.MaxWriteRate - Info.AdvisedWriteRate) * Fraction;
		}
	}
}


IPlatformWriteMonitorModule::FWritePermission FPlatformWriteMonitorModule::TryBeginWrite(const FSubscriberHandle& Handle, uint32 MinBytes, uint32 MaxBytes, uint32 EstimatedOps)
{
	FWritePermission Result;
	Result.AllowedBytes       = 0u;
	Result.AdvisedBytesPerSec = MAX_uint64;
	Result.AdvisedOpsPerMin   = 0u;
	Result.DeferMs            = 0u;

	FScopeLock Lock(&SubscribersLock);
	TSharedPtr<FWriteSubscriberState>* StatePtr = Subscribers.Find(Handle);
	if (!StatePtr)
	{
		UE_LOGF(LogPlatformWriteMonitor, Warning, "TryBeginWrite called with invalid subscriber handle");
		return Result;
	}
	FWriteSubscriberState* State = StatePtr->Get();

	RecomputeRates();

	const FPlatformWriteInfo& Info = CachedStats;
	const bool bByteLimited        = Info.ByteLimit > 0;
	const bool bOpsLimited         = Info.OpsLimit > 0;

	// narrow the advised rates now that we have live subscriber state
	if (bByteLimited && State->WriteRate > 0.0 && State->WriteRate < double(MAX_uint64))
	{
		Result.AdvisedBytesPerSec = uint64(State->WriteRate);
	}
	if (bOpsLimited && State->OpsRate > 0.0)
	{
		Result.AdvisedOpsPerMin = State->OpsRate;
	}

	static const double MiB = 1024.0 * 1024.0;
	UE_LOGF(LogPlatformWriteMonitor, VeryVerbose, "TryBeginWrite (%ls). Urgency=%ls  Rate=%.3fMiB/s  BytesRemaining=%.2fMiB  OpsRemaining=%u  MinBytes=%u", State->Name, LexToString(State->Urgency), State->WriteRate / MiB, double(Info.BytesRemaining) / MiB, Info.OpsRemaining, MinBytes);

	// unconstrained: no active provider
	if (!bByteLimited && !bOpsLimited)
	{
		Result.AllowedBytes = MaxBytes;
		return Result;
	}

	// if we hit the limits then retry later (panic mode)
	if ((bByteLimited && Info.BytesRemaining == 0) || (bOpsLimited && Info.OpsRemaining == 0))
	{
		State->DelayReasonMsg = TEXT("panic! platform limit hit");
		Result.DeferMs = GetMaxWaitMs();
		return Result;
	}

	// hard ops gate: don't grant if this write alone would overdraw the remaining budget
	if (bOpsLimited && EstimatedOps > 0 && EstimatedOps > Info.OpsRemaining)
	{
		State->DelayReasonMsg = TEXT("insufficient ops remaining");
		Result.DeferMs = GetMaxWaitMs();
		return Result;
	}

	// honor the write interval computed during the previous update
	const int64 Cycles = FPlatformTime::Cycles64();
	if (Cycles < State->NextAllowedCycles)
	{
		const int64 RemainingCycles = State->NextAllowedCycles - Cycles;
		const double WaitSeconds    = double(RemainingCycles) * FPlatformTime::GetSecondsPerCycle64();
		Result.DeferMs = uint32(FMath::Min(WaitSeconds * 1000.0, double(MAX_uint32)));
		return Result;
	}

	// on non-ops-limited platforms, suppress non-urgent writes to avoid a trickle of tiny writes - but allow a periodic write to flush any accumulated data
	if (!bOpsLimited && MinBytes == 0 && State->Urgency == EWriteUrgency::Idle)
	{
		if (Cycles < State->NextLowDemandCycles)
		{
			const int64 RemainingCycles = State->NextLowDemandCycles - Cycles;
			const double WaitSeconds    = double(RemainingCycles) * FPlatformTime::GetSecondsPerCycle64();
			State->DelayReasonMsg = TEXT("low urgency, no trickle writes");
			Result.DeferMs = uint32(FMath::Clamp(WaitSeconds * 1000.0, double(GetMinWaitMs()), double(GetMaxWaitMs()))); // @todo: could allow trickle writes if they've waited long enough and we're got ops to spare
			return Result;
		}
		State->NextLowDemandCycles = Cycles + int64(FPlatformTime::SecondsToCycles64(GetMaxWaitMs() / 1000.0));
	}

	// on ops-limited platforms, hold writes until demand crosses the minimum threshold so we don't burn precious ops on tiny writes that can be batched later;
	// after a short escalating backoff, force through so callers don't loop indefinitely when no busier demand materializes
	if (bOpsLimited && State->Urgency == EWriteUrgency::Idle)
	{
		static constexpr uint32 IdleOpsBreakoutThreshold = 5;
		if (State->IdleOpsSaveCount < IdleOpsBreakoutThreshold)
		{
			State->IdleOpsSaveCount++;
			State->DelayReasonMsg = TEXT("saving ops for busier demand");
			Result.DeferMs = GetMinWaitMs() * State->IdleOpsSaveCount;
			return Result;
		}
		State->IdleOpsSaveCount = 0; // we've held them long enough
	}

	// set the time between writes to respect the ops rate if we have one, otherwise derive it from the write limits (favoring fewer, larger writes)
	const double WriteIntervalSeconds = ComputeWriteIntervalSeconds(State, EstimatedOps, MaxBytes);

	// determine how much we can write in the interval so we respect the write rate and limit
	uint32 WriteAllowance = MaxBytes;
	if (State->WriteRate > 0.0 && WriteIntervalSeconds > 0.0)
	{
		WriteAllowance = FMath::Min(WriteAllowance, uint32(State->WriteRate * WriteIntervalSeconds));
	}
	if (bByteLimited)
	{
		WriteAllowance = FMath::Min(WriteAllowance, uint32(FMath::Min(Info.BytesRemaining, uint64(MAX_uint32))));
	}

	// early out if there's nothing to write
	if (WriteAllowance == 0)
	{
		State->DelayReasonMsg = TEXT("rate yields zero this interval");
		Result.DeferMs = GetMinWaitMs();
		return Result;
	}

	// if our computed allowance is too small, wait until we will be able to offer more
	if (MinBytes > 0 && WriteAllowance < MinBytes)
	{
		State->DelayReasonMsg = TEXT("below caller min write size");
		Result.DeferMs = (State->WriteRate > 0.0)
			? uint32(FMath::Min(double(MinBytes) / State->WriteRate * 1000.0, double(MAX_uint32)))
			: GetMinWaitMs();
		return Result;
	}

	State->NextAllowedCycles = Cycles + int64(FPlatformTime::SecondsToCycles64(WriteIntervalSeconds));
	State->DelayReasonMsg   = TEXT("honoring write rate");

	UE_LOGF(LogPlatformWriteMonitor, Verbose, "TryBeginWrite (%ls). %.2f MiB pending, allowance is %.4f MiB, next write in %.3fs", State->Name, double(MaxBytes) / MiB, double(WriteAllowance) / MiB, WriteIntervalSeconds);

	Result.AllowedBytes = WriteAllowance;
	return Result;
}


uint32 FPlatformWriteMonitorModule::EndWrite(const FSubscriberHandle& Handle, uint32 ActualBytesWritten, uint32 ActualOps)
{
	FScopeLock Lock(&SubscribersLock);
	TSharedPtr<FWriteSubscriberState>* StatePtr = Subscribers.Find(Handle);
	if (!StatePtr)
	{
		UE_LOGF(LogPlatformWriteMonitor, Warning, "EndWrite called with invalid subscriber handle");
		return 0;
	}
	FWriteSubscriberState* State = StatePtr->Get();

	State->LastWrittenBytes = ActualBytesWritten;

	const double ActualIntervalSeconds = ComputeWriteIntervalSeconds(State, ActualOps, ActualBytesWritten);
	const uint32 ActualIntervalMs      = uint32(FMath::Min(ActualIntervalSeconds * 1000.0, double(MAX_uint32)));

	const int64 Cycles = FPlatformTime::Cycles64();

	// correct the gate if actuals consumed more time than the estimate set in TryBeginWrite
	if (ActualIntervalSeconds > 0.0)
	{
		const int64 ActualIntervalCycles = int64(FPlatformTime::SecondsToCycles64(ActualIntervalSeconds));
		State->NextAllowedCycles = FMath::Max(State->NextAllowedCycles, Cycles + ActualIntervalCycles);
	}

	uint32 RemainingMs = 0;
	if (State->NextAllowedCycles > Cycles)
	{
		const int64 RemainingCycles = State->NextAllowedCycles - Cycles;
		RemainingMs = uint32(FMath::Min(double(RemainingCycles) * FPlatformTime::GetSecondsPerCycle64() * 1000.0, double(MAX_uint32)));
	}

	return FMath::Max(ActualIntervalMs, RemainingMs);
}



#if !UE_BUILD_SHIPPING

static FAutoConsoleCommand CmdDebugShow(
	TEXT("PlatformWrite.DebugShow"),
	TEXT("Toggle on-screen disk write stats."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteMonitorModule>("PlatformWriteMonitor");
		if (Module)
		{
			Module->ToggleInfoDisplay();
		}
	})
);

static FAutoConsoleCommand CmdDebugShowSubscribers(
	TEXT("PlatformWrite.DebugShowSubscribers"),
	TEXT("Toggle on-screen per-subscriber write budget stats."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteMonitorModule>("PlatformWriteMonitor");
		if (Module)
		{
			Module->ToggleSubscriberDisplay();
		}
	})
);

static FAutoConsoleCommand CmdDebugTest(
	TEXT("PlatformWrite.DebugTest"),
	TEXT("[NumWrites=10] [MiBPerWrite=0.5] [SecondsPerWrite=2.0] Write test data to exercise disk write stats."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteMonitorModule>("PlatformWriteMonitor");
		if (Module)
		{
			const int32 NumWrites       = Args.Num() > 0 ? FMath::Max(1, FCString::Atoi(*Args[0])) : 10;
			const float MiBPerWrite     = Args.Num() > 1 ? FCString::Atof(*Args[1]) : 0.5f;
			const float SecondsPerWrite = Args.Num() > 2 ? FMath::Max(0.0f, FCString::Atof(*Args[2])) : 2.0f;
			Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
		}
	})
);

static FAutoConsoleCommand CmdDebugExhaustTest(
	TEXT("PlatformWrite.DebugExhaustTest"),
	TEXT("[WindowSeconds=<platform window>] Run a write test to exhaust the platform's byte limit."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteMonitorModule>("PlatformWriteMonitor");
		if (Module)
		{
			const FPlatformWriteInfo& Stats = Module->GetLatestWriteInfo();
			if (Stats.ByteLimit > 0)
			{
				const float PlatformWindowS = Stats.WindowMS / 1000.0f;
				const float TestWindowS     = Args.Num() > 0 ? FMath::Max(1.0f, FCString::Atof(*Args[0])) : PlatformWindowS;
				const float WindowScale     = TestWindowS / PlatformWindowS;
				const float ByteLimitMiB = Stats.ByteLimit / (1024.0f * 1024.0f);
				const float RemainingMiB = Stats.BytesRemaining / (1024.0f * 1024.0f);

				if (Stats.OpsLimit > 0)
				{
					// ops-constrained: compress ops into the test window but write only the remaining budget
					const int32 NumWrites       = FMath::Max(1, (int32)(Stats.OpsLimit * WindowScale));
					const float SecondsPerWrite = TestWindowS / NumWrites;
					const float MiBPerWrite     = RemainingMiB / NumWrites;
					Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
				}
				else
				{
					// bytes-only: spread the remaining budget across the test window; StartDebugTest caps individual writes and scales NumWrites accordingly
					const float SecondsPerWrite = 2.0f;
					const int32 NumWrites       = FMath::Max(1, (int32)(TestWindowS / SecondsPerWrite));
					const float MiBPerWrite     = RemainingMiB / NumWrites;
					Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
				}
			}
		}
	})
);

// this can be used to confirm the advised rate is correct. As long as nothing else is writing, the advised rate should remain unchanged while the test is running.
static FAutoConsoleCommand CmdDebugAdvisedTest(
	TEXT("PlatformWrite.DebugAdvisedTest"),
	TEXT("[Seconds=30] Write at the current advised rate for the given duration."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FPlatformWriteMonitorModule* Module = FModuleManager::LoadModulePtr<FPlatformWriteMonitorModule>("PlatformWriteMonitor");
		if (Module)
		{
			const FPlatformWriteInfo& Stats = Module->GetLatestWriteInfo();
			if (Stats.ByteLimit > 0 && Stats.AdvisedWriteRate > 0 && Stats.AdvisedWriteRate != MAX_uint64)
			{
				const float DurationS      = Args.Num() > 0 ? FMath::Max(1.0f, FCString::Atof(*Args[0])) : 30.0f;
				const float AdvisedMiBPerS = Stats.AdvisedWriteRate / (1024.0f * 1024.0f);

				if (Stats.AdvisedOpsRate > 0 && Stats.AdvisedOpsRate != MAX_uint32)
				{
					// ops-constrained: space writes at the advised op rate
					const int32 NumWrites       = FMath::Max(1, (int32)(DurationS * Stats.AdvisedOpsRate / 60.0f));
					const float SecondsPerWrite = DurationS / NumWrites;
					const float MiBPerWrite     = AdvisedMiBPerS * SecondsPerWrite;
					Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
				}
				else
				{
					// bytes-only: write at the advised rate once per interval
					const float SecondsPerWrite = 2.0f;
					const int32 NumWrites       = FMath::Max(1, (int32)(DurationS / SecondsPerWrite));
					const float MiBPerWrite     = AdvisedMiBPerS * SecondsPerWrite;
					Module->StartDebugTest(NumWrites, MiBPerWrite, SecondsPerWrite);
				}
			}
		}
	})
);

void FPlatformWriteMonitorModule::ToggleInfoDisplay()
{
	bShowInfoLines = !bShowInfoLines;
}

void FPlatformWriteMonitorModule::ToggleSubscriberDisplay()
{
	bShowSubscriberLines = !bShowSubscriberLines;
}


void FPlatformWriteMonitorModule::StartDebugTest(int32 NumWrites, float MiBPerWrite, float SecondsPerWrite)
{
	if (bTestRunning)
	{
		UE_LOG(LogTemp, Warning, TEXT("DiskWriteTest: a test is already running"));
		return;
	}

	struct FTestState
	{
		int32         WritesRemaining;
		float         TimeSinceLastWrite;
		float         SecondsPerWrite;
		int64                        BytesPerWrite;
		TArray<uint8> Buffer;
		FString       Path;
		TUniquePtr<IFileHandle>      Handle;
		FThreadSafeBool              bWriteInProgress{false};
	};

	// sanitize the parameters so the write size doesn't go over our reasonable buffer size
	constexpr float MaxMiBPerWrite = 128.0f;
	const float ActualMiBPerWrite  = FMath::Min(FMath::Max(0.0f, MiBPerWrite), MaxMiBPerWrite);
	const float WriteScale         = ActualMiBPerWrite > 0.0f ? FMath::Max(1.0f, MiBPerWrite / ActualMiBPerWrite) : 1.0f;
	const int64 BytesPerWrite      = FMath::Max(1LL, (int64)(ActualMiBPerWrite * 1024 * 1024));


	TSharedPtr<FTestState> State = MakeShared<FTestState>();
	State->WritesRemaining    = FMath::Max(1, (int32)(NumWrites * WriteScale));
	State->SecondsPerWrite    = SecondsPerWrite / WriteScale;
	State->TimeSinceLastWrite = State->SecondsPerWrite; // this ensures first write fires immediately
	State->BytesPerWrite      = BytesPerWrite;
	State->Buffer.SetNumZeroed(BytesPerWrite);
	const FString SaveDir = FPaths::HasProjectPersistentDownloadDir() ? FPaths::ProjectPersistentDownloadDir() : FPaths::ProjectSavedDir();
	State->Path = SaveDir / TEXT("DiskMonTest.tmp");
	State->Handle = TUniquePtr<IFileHandle>(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*State->Path));
	if (!State->Handle)
	{
		UE_LOG(LogTemp, Warning, TEXT("DiskWriteTest: failed to open %s"), *State->Path);
		return;
	}

	bTestRunning = true;
	UE_LOG(LogTemp, Log, TEXT("Starting DiskWriteTest: %d x %.2f MiB every %.1fs -> %s"), NumWrites, MiBPerWrite, SecondsPerWrite, *State->Path);
	auto WriteMonitorTest = [this, State](float DeltaTime)
	{
		if (State->WritesRemaining <= 0 && !State->bWriteInProgress)
		{
			UE_LOG(LogTemp, Log, TEXT("Finished DiskWriteTest for %s"), *State->Path);
			State->Handle.Reset(); // closes the file before we delete
			IFileManager::Get().Delete(*State->Path);
			bTestRunning = false;
			return false;
		}

		State->TimeSinceLastWrite += DeltaTime;
		if (State->TimeSinceLastWrite >= State->SecondsPerWrite && !State->bWriteInProgress)
		{
			State->bWriteInProgress = true;
			State->TimeSinceLastWrite -= State->SecondsPerWrite;
			State->WritesRemaining--;
			Async(EAsyncExecution::ThreadPool, [State]()
			{
				UE_LOG(LogTemp, Log, TEXT("DiskWriteTest : writing %lld bytes (%d writes remaining)"), State->BytesPerWrite, State->WritesRemaining);
				State->Handle->Write(State->Buffer.GetData(), State->BytesPerWrite);
				State->bWriteInProgress = false;
			});
		}

		return true;
	};
	FTSTicker::GetCoreTicker().AddTicker(TEXT("WriteMonitorTest"), 0.0f, WriteMonitorTest);
}

void FPlatformWriteMonitorModule::OnGetOnScreenMessages(FCoreDelegates::FSeverityMessageMap& OutMessages)
{
	using ESeverity = FCoreDelegates::EOnScreenMessageSeverity;

	auto GetPercentSeverity = [](float Percent)
	{
		if (Percent > 75.0f) return ESeverity::Error;
		if (Percent > 50.0f) return ESeverity::Warning;
		return ESeverity::Info;
	};

	IPlatformWriteMonitorProvider* Provider = GetProvider();

	if (Provider && CachedStats.ByteLimit > 0)
	{
		const float ByteLimitMiB    = CachedStats.ByteLimit / (1024.0f * 1024.0f);
		const float BytesWrittenMiB = ByteLimitMiB - CachedStats.BytesRemaining / (1024.0f * 1024.0f);
		const float BytePercent     = BytesWrittenMiB / ByteLimitMiB * 100.0f;
		const ESeverity Severity    = GetPercentSeverity(BytePercent);
		if (bShowInfoLines || Severity != ESeverity::Info)
		{
			const FString AdvisedStr = CachedStats.AdvisedWriteRate == MAX_uint64 ? TEXT("unlimited") : FString::Printf(TEXT("%.3f MiB/s"), CachedStats.AdvisedWriteRate / (1024.0f * 1024.0f));
			const FString MaxStr     = CachedStats.MaxWriteRate     == MAX_uint64 ? TEXT("unlimited") : FString::Printf(TEXT("%.3f MiB/s"), CachedStats.MaxWriteRate     / (1024.0f * 1024.0f));
			OutMessages.Add(Severity, FText::FromString(
				FString::Printf(TEXT("Platform write: %.1f / %.1f MiB (%.1f%%)  Window: %llumin  Advised: %s  Max: %s"),
					BytesWrittenMiB, ByteLimitMiB, BytePercent, CachedStats.WindowMS / 60000, *AdvisedStr, *MaxStr)));
		}
	}

	if (Provider && CachedStats.OpsLimit > 0)
	{
		const uint32 OpsCount    = CachedStats.OpsLimit - FMath::Min(CachedStats.OpsRemaining, CachedStats.OpsLimit);
		const float OpsPercent   = (float)OpsCount / CachedStats.OpsLimit * 100.0f;
		const ESeverity Severity = GetPercentSeverity(OpsPercent);
		if (bShowInfoLines || Severity != ESeverity::Info)
		{
			OutMessages.Add(Severity, FText::FromString(
				FString::Printf(TEXT("Platform write: %u / %u ops (%.1f%%)  Advised: %u ops/min"),
					OpsCount, CachedStats.OpsLimit, OpsPercent, CachedStats.AdvisedOpsRate)));
		}
	}

	if (bShowInfoLines)
	{
		if (Provider == nullptr)
		{
			OutMessages.Add(ESeverity::Info, FText::FromString(TEXT("Platform write: no registered platform provider")));
			return;
		}

		TArray<FString> ExtraLines;
		Provider->GetDebugLines(ExtraLines);
		for (const FString& Line : ExtraLines)
		{
			OutMessages.Add(ESeverity::Info, FText::FromString(Line));
		}

		if (bTestRunning)
		{
			OutMessages.Add(ESeverity::Warning, FText::FromString(TEXT("Platform write: debug test running...")));
		}
	}

	if (bShowSubscriberLines)
	{
		static const double MiB = 1024.0 * 1024.0;
		const int64 NowCycles   = FPlatformTime::Cycles64();

		FScopeLock ScopeLock(&SubscribersLock);
		for (const TPair<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>>& Pair : Subscribers)
		{
			const FWriteSubscriberState* Subscriber = Pair.Value.Get();

			const float LastMiB             = Subscriber->LastWrittenBytes / float(MiB);
			const double NextAllowedSeconds = (Subscriber->NextAllowedCycles > NowCycles) ? double(Subscriber->NextAllowedCycles - NowCycles) * FPlatformTime::GetSecondsPerCycle64() : 0.0;

			FString RateStr;
			if (Subscriber->WriteRate >= double(MAX_int32))
			{
				RateStr = TEXT("unlimited");
			}
			else
			{
				RateStr = FString::Printf(TEXT("%.3f MiB/s"), Subscriber->WriteRate / MiB);
			}

			FString OpsStr;
			if (Subscriber->OpsRate > 0.0)
			{
				OpsStr = FString::Printf(TEXT("  ops=%.0f/min"), Subscriber->OpsRate);
			}

			FString WaitStr;
			if (NextAllowedSeconds > 0.0)
			{
				if (Subscriber->DelayReasonMsg != nullptr)
				{
					WaitStr = FString::Printf(TEXT("  waiting %.3fs (%s)"), NextAllowedSeconds, Subscriber->DelayReasonMsg);
				}
				else
				{
					WaitStr = FString::Printf(TEXT("  waiting %.3fs"), NextAllowedSeconds);
				}
			}
			else
			{
				WaitStr = TEXT("  ready");
			}


			OutMessages.Add(ESeverity::Info, FText::FromString(FString::Printf(TEXT("%s write throttler: %s  lastwrite=%.4f MiB  rate=%s%s%s"), Subscriber->Name, LexToString(Subscriber->Urgency), LastMiB, *RateStr, *OpsStr, *WaitStr)));
		}
	}
}

#endif // !UE_BUILD_SHIPPING


IMPLEMENT_MODULE(FPlatformWriteMonitorModule, PlatformWriteMonitor);
