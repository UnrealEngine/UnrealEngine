// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlatformWriteMonitorModule.h"
#include "PlatformWriteMonitorProvider.h"
#include "Features/IModularFeatures.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/StringBuilder.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/ThreadSafeBool.h"
#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/CountersTrace.h"

TRACE_DECLARE_MEMORY_COUNTER(DiskWriteBytesWritten,     TEXT("PlatformWriteMonitor/BytesWritten"));
TRACE_DECLARE_MEMORY_COUNTER(DiskWriteBudgetRemaining,  TEXT("PlatformWriteMonitor/BudgetRemaining"));
TRACE_DECLARE_INT_COUNTER(DiskWriteOpsCount,            TEXT("PlatformWriteMonitor/OpsCount"));
TRACE_DECLARE_INT_COUNTER(DiskWriteOpsRemaining,        TEXT("PlatformWriteMonitor/OpsRemaining"));
TRACE_DECLARE_INT_COUNTER(DiskWriteAdvisedWriteRate,    TEXT("PlatformWriteMonitor/AdvisedWriteRateBytesPerSec"));
TRACE_DECLARE_INT_COUNTER(DiskWriteAdvisedOpsRate,      TEXT("PlatformWriteMonitor/AdvisedOpsRatePerMin"));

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

float GIdleTrickleOpsRemainingFraction = 0.9f;
static FAutoConsoleVariableRef CVarIdleTrickleOpsRemainingFraction(
	TEXT("PlatformWrite.IdleTrickleOpsRemainingFraction"),
	GIdleTrickleOpsRemainingFraction,
	TEXT("Minimum fraction of the ops budget that must remain (0-1) before idle trickle writes are allowed."));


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
		ModularFeatureRegisteredHandle = IModularFeatures::Get().OnModularFeatureRegistered().AddRaw(this, &FPlatformWriteMonitorModule::OnModularFeatureRegistered);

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

		TryCacheInitialStats();
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		IModularFeatures::Get().OnModularFeatureRegistered().Remove(ModularFeatureRegisteredHandle);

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

	virtual FPlatformWriteInfo GetLatestWriteInfo() const override
	{
		FRWScopeLock Lock(CachedInfoLock, SLT_ReadOnly);
		return CachedInfo;
	}

	virtual FSubscriberHandle RegisterWriteSubscriber(const TCHAR* Name, const FSubscriberConfig& Config) override;
	virtual void UnregisterWriteSubscriber(FSubscriberHandle& Handle) override;
	virtual void UpdateDemand(const FSubscriberHandle& Handle, EWriteUrgency Urgency) override;
	virtual FWritePermission TryBeginWrite(const FSubscriberHandle& Handle, uint32 MinBytes, uint32 MaxBytes) override;
	virtual uint32 EndWrite(const FSubscriberHandle& Handle, uint32 ActualBytesWritten, uint32 AdditionalBytesWritten = 0) override;

private:
	void OnEndFrame()
	{
		if (IPlatformWriteMonitorProvider* Provider = GetProvider())
		{
			const FPlatformWriteInfo Info = Provider->GetLatestWriteInfo();
			{
				FRWScopeLock Lock(CachedInfoLock, SLT_Write);
				CachedInfo = Info;
			}

			if (GPlatformWriteMonitorCollectStats)
			{
				if (Info.ByteLimit > 0)
				{
					const int64 BytesWritten = FMath::Max<int64>(0, (int64)Info.ByteLimit - (int64)Info.BytesRemaining);

					TRACE_COUNTER_SET(DiskWriteBytesWritten,    BytesWritten);
					TRACE_COUNTER_SET(DiskWriteBudgetRemaining, (int64)Info.BytesRemaining);
					TRACE_COUNTER_SET(DiskWriteAdvisedWriteRate, (int64)Info.AdvisedWriteRate);

					CSV_CUSTOM_STAT_DEFINED(BytesWrittenMiB,    (int32)(BytesWritten / (1024 * 1024)),        ECsvCustomStatOp::Set);
					CSV_CUSTOM_STAT_DEFINED(BudgetRemainingMiB, (int32)(Info.BytesRemaining / (1024 * 1024)), ECsvCustomStatOp::Set);
				}

				if (Info.OpsLimit > 0)
				{
					const uint32 OpsCount = Info.OpsLimit - FMath::Min(Info.OpsRemaining, Info.OpsLimit);

					TRACE_COUNTER_SET(DiskWriteOpsCount,     (int64)OpsCount);
					TRACE_COUNTER_SET(DiskWriteOpsRemaining, (int64)Info.OpsRemaining);
					TRACE_COUNTER_SET(DiskWriteAdvisedOpsRate, (int64)Info.AdvisedOpsRate);

					CSV_CUSTOM_STAT_DEFINED(OpsCount,     (int32)OpsCount,            ECsvCustomStatOp::Set);
					CSV_CUSTOM_STAT_DEFINED(OpsRemaining, (int32)Info.OpsRemaining,   ECsvCustomStatOp::Set);
				}
			}

#if !UE_BUILD_SHIPPING
			const float DeltaSeconds = FApp::GetDeltaTime();
			if (Info.ByteLimit > 0)
			{
				switch (Info.ByteQuota)
				{
					case EPlatformWriteQuota::Caution:  ByteQuotaCautionSeconds  += DeltaSeconds; break;
					case EPlatformWriteQuota::Exceeded: ByteQuotaExceededSeconds += DeltaSeconds; break;
					default: break;
				}
			}
			if (Info.OpsLimit > 0)
			{
				switch (Info.OpsQuota)
				{
					case EPlatformWriteQuota::Caution:  OpsQuotaCautionSeconds  += DeltaSeconds; break;
					case EPlatformWriteQuota::Exceeded: OpsQuotaExceededSeconds += DeltaSeconds; break;
					default: break;
				}
			}
#endif // !UE_BUILD_SHIPPING
		}
	}

	void OnModularFeatureRegistered(const FName& Type, class IModularFeature* /*ModularFeature*/)
	{
		if (Type == IPlatformWriteMonitorProvider::GetModularFeatureName())
		{
			TryCacheInitialStats();
		}
	}

	void TryCacheInitialStats()
	{
		if (IPlatformWriteMonitorProvider* Provider = GetProvider())
		{
			{
				FRWScopeLock Lock(CachedInfoLock, SLT_Write);
				CachedInfo = Provider->GetLatestWriteInfo();
			}

			// now we have a provider, don't need to know about any others
			IModularFeatures::Get().OnModularFeatureRegistered().Remove(ModularFeatureRegisteredHandle);
			ModularFeatureRegisteredHandle.Reset();
		}
	}


	FDelegateHandle EndFrameHandle;
	FDelegateHandle ModularFeatureRegisteredHandle;

	mutable FRWLock CachedInfoLock;
	FPlatformWriteInfo CachedInfo;


	// ...write throttling support...

	class FWriteSubscriberState
	{
	public:
		FString                                        Name;
		IPlatformWriteMonitorModule::FSubscriberConfig Config;
		IPlatformWriteMonitorModule::EWriteUrgency     Urgency             = IPlatformWriteMonitorModule::EWriteUrgency::Normal;

		int64                                          NextAllowedCycles   = 0;
		int64                                          NextLowDemandCycles = 0;

		uint32                                         LastWrittenBytes    = 0;
		double                                         LastWriteRate       = 0.0; // bytes/s
		double                                         LastOpsRate         = 0.0; // ops/min
		IPlatformWriteMonitorModule::EWriteUrgency     LastUrgency         = IPlatformWriteMonitorModule::EWriteUrgency::Normal;
		float                                          LastWriteSeconds    = 0.0f;
		const TCHAR*                                   DelayReasonMsg      = nullptr;
	};

	FCriticalSection SubscribersLock;
	TMap<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>> Subscribers;
	int32 NextSubscriberId = 0;

	double ComputeWriteIntervalSeconds(const FPlatformWriteInfo& Info, double WriteRate, double OpsRate, uint32 Ops, uint32 Bytes) const;
	static const TCHAR* LexToString(IPlatformWriteMonitorModule::EWriteUrgency Urgency);
	static const TCHAR* LexToString(EPlatformWriteQuota Quota);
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

	// total time spent at each quota state, for debug display
	float ByteQuotaCautionSeconds  = 0.0f;
	float ByteQuotaExceededSeconds = 0.0f;
	float OpsQuotaCautionSeconds   = 0.0f;
	float OpsQuotaExceededSeconds  = 0.0f;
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

	UE_LOGF(LogPlatformWriteMonitor, Log, "RegisterWriteSubscriber: %ls", Name);
	return Handle;
}


void FPlatformWriteMonitorModule::UnregisterWriteSubscriber(FSubscriberHandle& Handle)
{
	FScopeLock Lock(&SubscribersLock);
	Subscribers.Remove(Handle);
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
	}
}


const TCHAR* FPlatformWriteMonitorModule::LexToString(IPlatformWriteMonitorModule::EWriteUrgency Urgency)
{
	switch (Urgency)
	{
		case IPlatformWriteMonitorModule::EWriteUrgency::Idle:        return TEXT("Idle");
		case IPlatformWriteMonitorModule::EWriteUrgency::Burst:       return TEXT("Burst");
		case IPlatformWriteMonitorModule::EWriteUrgency::Unthrottled: return TEXT("Unthrottled");
		default:                                                      return TEXT("Normal");
	}
}


const TCHAR* FPlatformWriteMonitorModule::LexToString(EPlatformWriteQuota Quota)
{
	switch (Quota)
	{
		case EPlatformWriteQuota::Exceeded: return TEXT("Exceeded");
		case EPlatformWriteQuota::Caution:  return TEXT("Caution");
		default:                            return TEXT("Normal");
	}
}


double FPlatformWriteMonitorModule::ComputeWriteIntervalSeconds(const FPlatformWriteInfo& Info, double WriteRate, double OpsRate, uint32 Ops, uint32 Bytes) const
{
	// Interval between writes: takes Max of the ops-rate and byte-rate intervals so both limits are honored on platforms where both apply.
	double WriteIntervalSeconds = GetCappedDeltaTime();
	if (Info.OpsLimit > 0 && OpsRate > 0.0 && Ops > 0)
	{
		WriteIntervalSeconds = FMath::Max(WriteIntervalSeconds, (60.0 / OpsRate) * double(Ops));
	}
	if (WriteRate > 0.0 && Bytes > 0 && Bytes != MAX_uint32)
	{
		WriteIntervalSeconds = FMath::Max(WriteIntervalSeconds, double(Bytes) / WriteRate);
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


IPlatformWriteMonitorModule::FWritePermission FPlatformWriteMonitorModule::TryBeginWrite(const FSubscriberHandle& Handle, uint32 MinBytes, uint32 MaxBytes)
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

	IPlatformWriteMonitorProvider* Provider = GetProvider();
	const uint32 EstimatedOps = Provider ? Provider->EstimateOpsForWrite(MaxBytes) : 1;

	FPlatformWriteInfo Info = GetLatestWriteInfo();
	if (State->Config.FixedWriteRate != MAX_uint64)
	{
		Info.AdvisedWriteRate = State->Config.FixedWriteRate;
		Info.MaxWriteRate = Info.AdvisedWriteRate;
	}
	if (State->Config.FixedOpsRate != MAX_uint32)
	{
		Info.AdvisedOpsRate = State->Config.FixedOpsRate;
	}
	const bool bUnthrottled        = State->Urgency == EWriteUrgency::Unthrottled; // only the ops limit is honored but write rate is ignored. hard byte limits are still applied
	const bool bByteLimited        = Info.ByteLimit > 0;
	const bool bOpsLimited         = Info.OpsLimit > 0;

	// calculate the effective write rate: burst urgency allows writing at Max write rate instead of the Advised
	double WriteRate = double(MAX_int32);
	double OpsRate   = double(Info.AdvisedOpsRate);
	if (!bUnthrottled && Info.AdvisedWriteRate != MAX_uint64)
	{
		WriteRate = double(Info.AdvisedWriteRate);
		if (State->Urgency == EWriteUrgency::Burst && Info.MaxWriteRate > Info.AdvisedWriteRate && Info.MaxWriteRate != MAX_uint64)
		{
			WriteRate = double(Info.MaxWriteRate);
		}
	}

	// narrow the advised rates returned to the caller
	if (!bUnthrottled && bByteLimited && WriteRate < double(MAX_int32))
	{
		Result.AdvisedBytesPerSec = uint64(WriteRate);
	}
	if (bOpsLimited && OpsRate > 0.0)
	{
		Result.AdvisedOpsPerMin = uint32(OpsRate);
	}

	static const double MiB = 1024.0 * 1024.0;
	UE_LOGF(LogPlatformWriteMonitor, VeryVerbose, "TryBeginWrite (%ls). Urgency=%ls  Rate=%.3fMiB/s  BytesRemaining=%.2fMiB  OpsRemaining=%u  MinBytes=%u", *State->Name, LexToString(State->Urgency), WriteRate / MiB, double(Info.BytesRemaining) / MiB, Info.OpsRemaining, MinBytes);

	// unconstrained: no active provider
	if (!bByteLimited && !bOpsLimited)
	{
		Result.AllowedBytes = MaxBytes;
		return Result;
	}

	// if we hit the limits then retry later (panic mode)
	if ((bByteLimited && (Info.BytesRemaining == 0 || WriteRate <= 0.0))  ||  (bOpsLimited && (Info.OpsRemaining == 0 || OpsRate <= 0.0)))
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
		Result.DeferMs = uint32(FMath::Clamp(WaitSeconds * 1000.0, double(GetMinWaitMs()), double(MAX_uint32)));
		return Result;
	}

	// suppress non-urgent writes to avoid a trickle of tiny writes - but allow a periodic write to flush any accumulated data (if we have ops to spare)
	if (State->Urgency == EWriteUrgency::Idle)
	{
		if (bOpsLimited && Info.OpsRemaining < uint32(float(Info.OpsLimit) * GIdleTrickleOpsRemainingFraction))
		{
			State->DelayReasonMsg = TEXT("saving ops for busier demand");
			Result.DeferMs = GetMaxWaitMs();
			return Result;
		}

		if (Cycles < State->NextLowDemandCycles)
		{
			const int64 RemainingCycles = State->NextLowDemandCycles - Cycles;
			const double WaitSeconds    = double(RemainingCycles) * FPlatformTime::GetSecondsPerCycle64();
			State->DelayReasonMsg = TEXT("low urgency, no trickle writes");
			Result.DeferMs = uint32(FMath::Clamp(WaitSeconds * 1000.0, double(GetMinWaitMs()), double(GetMaxWaitMs())));
			return Result;
		}
	}

	// set the time between writes to respect the ops rate if we have one, otherwise derive it from the write limits (favoring fewer, larger writes)
	double WriteIntervalSeconds = ComputeWriteIntervalSeconds(Info, WriteRate, OpsRate, EstimatedOps, MaxBytes);

	// determine how much we can write in the interval so we respect the write rate and limit
	uint32 WriteAllowance = MaxBytes;
	if (WriteRate > 0.0 && WriteIntervalSeconds > 0.0)
	{
		WriteAllowance = FMath::Min(WriteAllowance, uint32(WriteRate * WriteIntervalSeconds));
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
		Result.DeferMs = uint32(FMath::Clamp(double(MinBytes) / WriteRate * 1000.0, double(GetMinWaitMs()), double(MAX_uint32)));
		return Result;
	}

	// recompute the write interval now we know how many bytes we're granting
	WriteIntervalSeconds = ComputeWriteIntervalSeconds(Info, WriteRate, OpsRate, EstimatedOps, WriteAllowance);

	// update the timers and record the grant
	if (State->Urgency == EWriteUrgency::Idle)
	{
		State->NextLowDemandCycles = Cycles + int64(FPlatformTime::SecondsToCycles64(GetMaxWaitMs() / 1000.0));
	}
	State->NextAllowedCycles = Cycles + int64(FPlatformTime::SecondsToCycles64(WriteIntervalSeconds));
	State->DelayReasonMsg    = nullptr;

	UE_LOGF(LogPlatformWriteMonitor, Verbose, "TryBeginWrite (%ls). %.2f MiB pending, allowance is %.2f MiB, next write in %.2fs", *State->Name, double(MaxBytes) / MiB, double(WriteAllowance) / MiB, WriteIntervalSeconds);
	State->LastWriteRate     = WriteRate;
	State->LastOpsRate       = OpsRate;
	State->LastUrgency       = State->Urgency;
	State->LastWriteSeconds  = (float)FPlatformTime::Seconds();

	Result.AllowedBytes = WriteAllowance;
	return Result;
}


uint32 FPlatformWriteMonitorModule::EndWrite(const FSubscriberHandle& Handle, uint32 ActualBytesWritten, uint32 AdditionalBytesWritten)
{
	FScopeLock Lock(&SubscribersLock);
	TSharedPtr<FWriteSubscriberState>* StatePtr = Subscribers.Find(Handle);
	if (!StatePtr)
	{
		UE_LOGF(LogPlatformWriteMonitor, Warning, "EndWrite called with invalid subscriber handle");
		return 0;
	}
	FWriteSubscriberState* State = StatePtr->Get();
	IPlatformWriteMonitorProvider* Provider = GetProvider();

	uint32 RevisedEstimatedOps = Provider ? Provider->EstimateOpsForWrite(ActualBytesWritten) : 1;

	// a second real write (e.g. a journal commit) may be a different file with its own commit-threshold
	// splitting, so its ops are estimated separately rather than folded into ActualBytesWritten above
	if (AdditionalBytesWritten > 0)
	{
		RevisedEstimatedOps += Provider ? Provider->EstimateOpsForWrite(AdditionalBytesWritten) : 1;
		ActualBytesWritten += AdditionalBytesWritten;
	}

	State->LastWrittenBytes = ActualBytesWritten;

	const FPlatformWriteInfo Info = GetLatestWriteInfo();
	const double ActualIntervalSeconds = ComputeWriteIntervalSeconds(Info, State->LastWriteRate, State->LastOpsRate, RevisedEstimatedOps, ActualBytesWritten);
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
			const FPlatformWriteInfo Info = Module->GetLatestWriteInfo();
			if (Info.ByteLimit > 0)
			{
				const float PlatformWindowS = Info.WindowMS / 1000.0f;
				const float TestWindowS     = Args.Num() > 0 ? FMath::Max(1.0f, FCString::Atof(*Args[0])) : PlatformWindowS;
				const float WindowScale     = TestWindowS / PlatformWindowS;
				const float RemainingMiB    = Info.BytesRemaining / (1024.0f * 1024.0f);

				if (Info.OpsLimit > 0)
				{
					// ops-constrained: compress ops into the test window but write only the remaining budget
					const int32 NumWrites       = FMath::Max(1, (int32)(Info.OpsLimit * WindowScale));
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
			const FPlatformWriteInfo Info = Module->GetLatestWriteInfo();
			if (Info.ByteLimit > 0 && Info.AdvisedWriteRate > 0 && Info.AdvisedWriteRate != MAX_uint64)
			{
				const float DurationS      = Args.Num() > 0 ? FMath::Max(1.0f, FCString::Atof(*Args[0])) : 30.0f;
				const float AdvisedMiBPerS = Info.AdvisedWriteRate / (1024.0f * 1024.0f);

				if (Info.AdvisedOpsRate > 0 && Info.AdvisedOpsRate != MAX_uint32)
				{
					// ops-constrained: space writes at the advised op rate
					const int32 NumWrites       = FMath::Max(1, (int32)(DurationS * Info.AdvisedOpsRate / 60.0f));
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

	auto GetQuotaSeverity = [](EPlatformWriteQuota Quota)
	{
		switch (Quota)
		{
			case EPlatformWriteQuota::Exceeded: return ESeverity::Error;
			case EPlatformWriteQuota::Caution:  return ESeverity::Warning;
			default:                            return ESeverity::Info;
		}
	};

	auto AppendQuotaText = [](FStringBuilderBase& Message, float CautionSeconds, float ExceededSeconds, EPlatformWriteQuota CurrentQuota)
	{
		if (CautionSeconds <= 0.0f && ExceededSeconds <= 0.0f) // don't show quota state unless we've got anything useful
		{
			return;
		}

		Message.Appendf(TEXT("  [Quota %s:"), LexToString(CurrentQuota));
		if (CautionSeconds > 0.0f)
		{
			Message.Appendf(TEXT("  %.*fs cautioned"), (CautionSeconds < 1.0f ? 1 : 0), CautionSeconds);
		}
		if (ExceededSeconds > 0.0f)
		{
			Message.Appendf(TEXT("  %.*fs exceeded"), (ExceededSeconds < 1.0f ? 1 : 0), ExceededSeconds);
		}
		Message.Append(TEXT("]"));
	};

	IPlatformWriteMonitorProvider* Provider = GetProvider();
	const FPlatformWriteInfo Info  = GetLatestWriteInfo();

	if (Provider && Info.ByteLimit > 0)
	{
		const float ByteLimitMiB    = Info.ByteLimit / (1024.0f * 1024.0f);
		const float BytesWrittenMiB = ByteLimitMiB - Info.BytesRemaining / (1024.0f * 1024.0f);
		const float BytePercent     = BytesWrittenMiB / ByteLimitMiB * 100.0f;
		const ESeverity Severity    = GetQuotaSeverity(Info.ByteQuota);
		if (bShowInfoLines || Severity != ESeverity::Info)
		{
			TStringBuilder<256> Message;
			Message.Appendf(TEXT("Platform write: %.1f / %.1f MiB (%.1f%%)  Window: %llumin  Advised: "), BytesWrittenMiB, ByteLimitMiB, BytePercent, Info.WindowMS / 60000);

			if (Info.AdvisedWriteRate == MAX_uint64)
			{
				Message.Append(TEXT("unlimited"));
			}
			else
			{
				Message.Appendf(TEXT("%.3f MiB/s"), Info.AdvisedWriteRate / (1024.0f * 1024.0f));
			}

			if (Info.MaxWriteRate != Info.AdvisedWriteRate) // don't show Max if it's not relevant
			{
				Message.Append(TEXT("  Max: "));
				if (Info.MaxWriteRate == MAX_uint64)
				{
					Message.Append(TEXT("unlimited"));
				}
				else
				{
					Message.Appendf(TEXT("%.3f MiB/s"), Info.MaxWriteRate / (1024.0f * 1024.0f));
				}
			}

			AppendQuotaText(Message, ByteQuotaCautionSeconds, ByteQuotaExceededSeconds, Info.ByteQuota);

			OutMessages.Add(Severity, FText::FromString(Message.ToString()));
		}
	}

	if (Provider && Info.OpsLimit > 0)
	{
		const uint32 OpsCount    = Info.OpsLimit - FMath::Min(Info.OpsRemaining, Info.OpsLimit);
		const float OpsPercent   = (float)OpsCount / Info.OpsLimit * 100.0f;
		const ESeverity Severity = GetQuotaSeverity(Info.OpsQuota);
		if (bShowInfoLines || Severity != ESeverity::Info)
		{
			TStringBuilder<256> Message;
			Message.Appendf(TEXT("Platform write: %u / %u ops (%.1f%%)  Advised: %u ops/min"), OpsCount, Info.OpsLimit, OpsPercent, Info.AdvisedOpsRate);

			AppendQuotaText(Message, OpsQuotaCautionSeconds, OpsQuotaExceededSeconds, Info.OpsQuota);

			OutMessages.Add(Severity, FText::FromString(Message.ToString()));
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

			const float LastMiB               = Subscriber->LastWrittenBytes / float(MiB);
			const float SecondsSinceLastWrite = Subscriber->LastWriteSeconds > 0.0f ? (float)FPlatformTime::Seconds() - Subscriber->LastWriteSeconds : -1.0f;
			const double NextAllowedSeconds   = (Subscriber->NextAllowedCycles > NowCycles) ? double(Subscriber->NextAllowedCycles - NowCycles) * FPlatformTime::GetSecondsPerCycle64() : 0.0;

			FString RateStr;
			if (Subscriber->LastWriteRate >= double(MAX_int32))
			{
				RateStr = TEXT("unlimited");
			}
			else
			{
				RateStr = FString::Printf(TEXT("%.3f MiB/s"), Subscriber->LastWriteRate / MiB);
			}

			FString OpsStr;
			if (Subscriber->LastOpsRate > 0.0)
			{
				OpsStr = FString::Printf(TEXT("  ops=%.0f/min"), Subscriber->LastOpsRate);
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
			else if (Subscriber->DelayReasonMsg != nullptr)
			{
				WaitStr = FString::Printf(TEXT("  deferred (%s)"), Subscriber->DelayReasonMsg);
			}
			else
			{
				WaitStr = TEXT("  ready");
			}


			const FString LastWriteStr = (SecondsSinceLastWrite >= 0.0f) ? FString::Printf(TEXT("  %.0fs ago"), SecondsSinceLastWrite) : FString(TEXT(""));
			OutMessages.Add(ESeverity::Info, FText::FromString(FString::Printf(TEXT("%s write throttler: %s%s  lastwrite=[%.2f MiB%s  %s  %s%s]"), *Subscriber->Name, LexToString(Subscriber->Urgency), *WaitStr, LastMiB, *LastWriteStr, LexToString(Subscriber->LastUrgency), *RateStr, *OpsStr)));
		}
	}
}

#endif // !UE_BUILD_SHIPPING


IMPLEMENT_MODULE(FPlatformWriteMonitorModule, PlatformWriteMonitor);
