// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlatformWriteMonitorModule.h"
#include "PlatformWriteMonitorProvider.h"
#include "Features/IModularFeatures.h"
#include "Misc/CoreDelegates.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeRWLock.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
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

		// try to load our debug support module when the engine is ready
		if (!IS_PROGRAM)
		{
			FCoreDelegates::GetOnPostEngineInit().AddLambda([]()
			{
				if (!FModuleManager::Get().LoadModule("PlatformWriteDebug"))
				{
					UE_LOGF(LogPlatformWriteMonitor, Warning, "Failed to load PlatformWriteDebug: debug console commands and on-screen stats will be unavailable.");
				}
			});
		}
#endif // !UE_BUILD_SHIPPING

		TryCacheInitialStats();
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		IModularFeatures::Get().OnModularFeatureRegistered().Remove(ModularFeatureRegisteredHandle);

#if !UE_BUILD_SHIPPING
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

#if !UE_BUILD_SHIPPING
	virtual void GetDebugInfo(FDebugInfo& OutInfo) const override
	{
		{
			FScopeLock Lock(&SubscribersLock);
			OutInfo.Subscribers.Reset(Subscribers.Num());
			for (const TPair<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>>& Pair : Subscribers)
			{
				OutInfo.Subscribers.Add(Pair.Value->DebugInfo);
			}
		}
		{
			FRWScopeLock Lock(CachedInfoLock, SLT_ReadOnly);
			OutInfo.TotalPerMinuteHistory = TotalPerMinuteHistory;
		}

		OutInfo.ByteQuotaCautionSeconds  = ByteQuotaCautionSeconds;
		OutInfo.ByteQuotaExceededSeconds = ByteQuotaExceededSeconds;
		OutInfo.OpsQuotaCautionSeconds   = OpsQuotaCautionSeconds;
		OutInfo.OpsQuotaExceededSeconds  = OpsQuotaExceededSeconds;
	}
#endif // !UE_BUILD_SHIPPING

private:
	void OnEndFrame()
	{
		if (IPlatformWriteMonitorProvider* Provider = GetProvider())
		{
			const FPlatformWriteInfo Info = Provider->GetLatestWriteInfo();

			FPlatformWriteInfo PrevInfo;
			{
				FRWScopeLock Lock(CachedInfoLock, SLT_Write);
				PrevInfo = CachedInfo;
				CachedInfo = Info;
			}

			if (GPlatformWriteMonitorCollectStats)
			{
				if (Info.ByteLimit > 0)
				{
					const int64 BytesWritten = FMath::Max<int64>(0, (int64)Info.ByteLimit - (int64)Info.BytesRemaining);

					TRACE_COUNTER_SET(DiskWriteBytesWritten,    BytesWritten);
					TRACE_COUNTER_SET(DiskWriteBudgetRemaining, (int64)Info.BytesRemaining);
					TRACE_COUNTER_SET(DiskWriteAdvisedWriteRate, (int64)Info.AdvisedBytesPerSec);

					CSV_CUSTOM_STAT_DEFINED(BytesWrittenMiB,    (int32)(BytesWritten / (1024 * 1024)),        ECsvCustomStatOp::Set);
					CSV_CUSTOM_STAT_DEFINED(BudgetRemainingMiB, (int32)(Info.BytesRemaining / (1024 * 1024)), ECsvCustomStatOp::Set);
				}

				if (Info.OpsLimit > 0)
				{
					const uint32 OpsCount = Info.OpsLimit - FMath::Min(Info.OpsRemaining, Info.OpsLimit);

					TRACE_COUNTER_SET(DiskWriteOpsCount,     (int64)OpsCount);
					TRACE_COUNTER_SET(DiskWriteOpsRemaining, (int64)Info.OpsRemaining);
					TRACE_COUNTER_SET(DiskWriteAdvisedOpsRate, (int64)Info.AdvisedOpsPerMin);

					CSV_CUSTOM_STAT_DEFINED(OpsCount,     (int32)OpsCount,            ECsvCustomStatOp::Set);
					CSV_CUSTOM_STAT_DEFINED(OpsRemaining, (int32)Info.OpsRemaining,   ECsvCustomStatOp::Set);
				}
			}

#if !UE_BUILD_SHIPPING
			// update the raw per-minute write counters
			if (PrevInfo.SnapshotCycles64 != 0 && PrevInfo.SnapshotCycles64 != Info.SnapshotCycles64)
			{
				const uint32 RawBytesWritten = (Info.ByteLimit > 0 && Info.BytesRemaining < PrevInfo.BytesRemaining) ? uint32(PrevInfo.BytesRemaining - Info.BytesRemaining) : 0;
				const uint32 RawOpsWritten   = (Info.OpsLimit  > 0 && Info.OpsRemaining  < PrevInfo.OpsRemaining)  ? (PrevInfo.OpsRemaining - Info.OpsRemaining) : 0;

				FRWScopeLock Lock(CachedInfoLock, SLT_Write);
				AccumulateMinuteSamples(TotalPerMinuteHistory, RawBytesWritten, RawOpsWritten);
			}

			// update quota states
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
		FString           Name;
		FSubscriberConfig Config;
		EWriteUrgency     Urgency             = EWriteUrgency::Normal;

		int64             NextAllowedCycles   = 0;
		int64             NextLowDemandCycles = 0;

		double            LastBytesPerSec     = 0.0;
		double            LastOpsPerMin       = 0.0;

		bool              bIsRegistered       = true;

#if !UE_BUILD_SHIPPING
		FSubscriberDebugInfo DebugInfo;
#endif // !UE_BUILD_SHIPPING
	};

	mutable FCriticalSection SubscribersLock;
	TMap<FSubscriberHandle, TSharedPtr<FWriteSubscriberState>> Subscribers;
	TMap<FString, FSubscriberHandle> NameToHandle; // every subscriber ever registered by name, active or not
	int32 NextSubscriberId = 0;

	double ComputeWriteIntervalSeconds(const FPlatformWriteInfo& Info, double WriteRate, double OpsRate, uint32 Ops, uint32 Bytes) const;
	static double GetCappedDeltaTime();
	static uint32 GetMaxWaitMs();
	static uint32 GetMinWaitMs();


	// ... debugging support ...

#if !UE_BUILD_SHIPPING
private:
	static void AccumulateMinuteSamples(FMinuteHistory& Buckets, uint32 BytesWritten, uint32 OpsWritten);

	TUniquePtr<IPlatformWriteMonitorProvider> MockProvider;
	FMinuteHistory TotalPerMinuteHistory;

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
	FScopeLock Lock(&SubscribersLock);

	if (FSubscriberHandle* ExistingHandle = NameToHandle.Find(Name))
	{
		TSharedPtr<FWriteSubscriberState>& ExistingState = Subscribers.FindChecked(*ExistingHandle);

		if (ensureMsgf(!ExistingState->bIsRegistered, TEXT("RegisterWriteSubscriber: '%ls' is already actively registered - unregister it first"), Name))
		{
			// retain the pacing & debug history. just reset the config and urgency.
			ExistingState->Config              = Config;
			ExistingState->bIsRegistered       = true;
			ExistingState->Urgency             = EWriteUrgency::Normal;
			ExistingState->NextLowDemandCycles = 0;
#if !UE_BUILD_SHIPPING
			ExistingState->DebugInfo.bIsRegistered = true;
			ExistingState->DebugInfo.Urgency  = EWriteUrgency::Normal;
#endif // !UE_BUILD_SHIPPING

			UE_LOGF(LogPlatformWriteMonitor, Log, "RegisterWriteSubscriber: %ls (reactivated)", Name);
			return *ExistingHandle;
		}

		return InvalidSubscriberHandle;
	}

	TSharedPtr<FWriteSubscriberState> State = MakeShared<FWriteSubscriberState>();
	State->Name   = Name;
	State->Config = Config;
#if !UE_BUILD_SHIPPING
	State->DebugInfo.Name = Name;
#endif // !UE_BUILD_SHIPPING

	const int32 Handle = ++NextSubscriberId;
	Subscribers.Add(Handle, State);
	NameToHandle.Add(Name, Handle);

	UE_LOGF(LogPlatformWriteMonitor, Log, "RegisterWriteSubscriber: %ls (new)", Name);
	return Handle;
}


void FPlatformWriteMonitorModule::UnregisterWriteSubscriber(FSubscriberHandle& Handle)
{
	FScopeLock Lock(&SubscribersLock);

	if (TSharedPtr<FWriteSubscriberState>* StatePtr = Subscribers.Find(Handle))
	{
		(*StatePtr)->bIsRegistered = false;
#if !UE_BUILD_SHIPPING
		(*StatePtr)->DebugInfo.bIsRegistered = false;
#endif // !UE_BUILD_SHIPPING
	}

	Handle = InvalidSubscriberHandle;
}


void FPlatformWriteMonitorModule::UpdateDemand(const FSubscriberHandle& Handle, EWriteUrgency Urgency)
{
	FScopeLock Lock(&SubscribersLock);
	TSharedPtr<FWriteSubscriberState>* StatePtr = Subscribers.Find(Handle);
	if (!StatePtr || !(*StatePtr)->bIsRegistered)
	{
		return;
	}
	FWriteSubscriberState* State = StatePtr->Get();
	if (State->Urgency != Urgency)
	{
		State->Urgency = Urgency;
#if !UE_BUILD_SHIPPING
		State->DebugInfo.Urgency = Urgency;
#endif // !UE_BUILD_SHIPPING
	}
}


const TCHAR* LexToString(IPlatformWriteMonitorModule::EWriteUrgency Urgency)
{
	switch (Urgency)
	{
		case IPlatformWriteMonitorModule::EWriteUrgency::Idle:        return TEXT("Idle");
		case IPlatformWriteMonitorModule::EWriteUrgency::Burst:       return TEXT("Burst");
		case IPlatformWriteMonitorModule::EWriteUrgency::Unthrottled: return TEXT("Unthrottled");
		default:                                                      return TEXT("Normal");
	}
}


const TCHAR* LexToString(EPlatformWriteQuota Quota)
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
	if (!StatePtr || !(*StatePtr)->bIsRegistered)
	{
		UE_LOGF(LogPlatformWriteMonitor, Warning, "TryBeginWrite called with invalid subscriber handle");
		return Result;
	}
	FWriteSubscriberState* State = StatePtr->Get();

	IPlatformWriteMonitorProvider* Provider = GetProvider();
	const uint32 EstimatedOps = Provider ? Provider->EstimateOpsForWrite(MaxBytes) : 1;

	FPlatformWriteInfo Info = GetLatestWriteInfo();
	if (State->Config.FixedWriteBytesPerSec != MAX_uint64)
	{
		Info.AdvisedBytesPerSec = State->Config.FixedWriteBytesPerSec;
		Info.MaxBytesPerSec = Info.AdvisedBytesPerSec;
	}
	if (State->Config.FixedOpsPerMin != MAX_uint32)
	{
		Info.AdvisedOpsPerMin = State->Config.FixedOpsPerMin;
		Info.MaxOpsPerMin = Info.AdvisedOpsPerMin;
	}
	const bool bUnthrottled        = State->Urgency == EWriteUrgency::Unthrottled;
	const bool bByteLimited        = Info.ByteLimit > 0;
	const bool bOpsLimited         = Info.OpsLimit > 0;

	// calculate the effective write/ops rate: burst urgency allows writing at the Max write/ops rates instead of the Advised
	double WriteRate = double(MAX_int32);
	double OpsRate   = double(MAX_int32);
	if (!bUnthrottled && Info.AdvisedBytesPerSec != MAX_uint64)
	{
		WriteRate = double(Info.AdvisedBytesPerSec);
		if (State->Urgency == EWriteUrgency::Burst && Info.MaxBytesPerSec > Info.AdvisedBytesPerSec && Info.MaxBytesPerSec != MAX_uint64)
		{
			WriteRate = double(Info.MaxBytesPerSec);
		}
	}
	if (!bUnthrottled)
	{
		OpsRate = double(Info.AdvisedOpsPerMin);
		if (State->Urgency == EWriteUrgency::Burst && Info.MaxOpsPerMin > Info.AdvisedOpsPerMin)
		{
			// the ops rate sets a floor on the interval between writes, so a byte-only burst cannot drain a buffer faster than one write per ops interval
			OpsRate = double(Info.MaxOpsPerMin);
		}
	}

	// narrow the advised rates returned to the caller
	if (!bUnthrottled && bByteLimited && WriteRate < double(MAX_int32))
	{
		Result.AdvisedBytesPerSec = uint64(WriteRate);
	}
	if (!bUnthrottled && bOpsLimited && OpsRate > 0.0)
	{
		Result.AdvisedOpsPerMin = uint32(OpsRate);
	}

	static const double MiB = 1024.0 * 1024.0;
	UE_LOGF(LogPlatformWriteMonitor, VeryVerbose, "TryBeginWrite (%ls). Urgency=%ls  Rate=%.3fMiB/s  BytesRemaining=%.2fMiB  OpsRemaining=%u  MinBytes=%u", *State->Name, LexToString(State->Urgency), WriteRate / MiB, double(Info.BytesRemaining) / MiB, Info.OpsRemaining, MinBytes);

	// unconstrained: no active provider
	if (!bByteLimited && !bOpsLimited)
	{
		Result.AllowedBytes = MaxBytes;
		State->LastBytesPerSec = WriteRate;
		State->LastOpsPerMin   = OpsRate;
		return Result;
	}

	// if we hit the limits then retry later (panic mode)
	if ((bByteLimited && (Info.BytesRemaining == 0 || WriteRate <= 0.0))  ||  (bOpsLimited && (Info.OpsRemaining == 0 || OpsRate <= 0.0)))
	{
#if !UE_BUILD_SHIPPING
		State->DebugInfo.DelayReasonMsg = TEXT("panic! platform limit hit");
#endif // !UE_BUILD_SHIPPING
		Result.DeferMs = GetMaxWaitMs();
		return Result;
	}

	// hard ops gate: don't grant if this write alone would overdraw the remaining budget
	if (bOpsLimited && EstimatedOps > 0 && EstimatedOps > Info.OpsRemaining)
	{
#if !UE_BUILD_SHIPPING
		State->DebugInfo.DelayReasonMsg = TEXT("insufficient ops remaining");
#endif // !UE_BUILD_SHIPPING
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
#if !UE_BUILD_SHIPPING
			State->DebugInfo.DelayReasonMsg = TEXT("saving ops for busier demand");
#endif // !UE_BUILD_SHIPPING
			Result.DeferMs = GetMaxWaitMs();
			return Result;
		}

		if (Cycles < State->NextLowDemandCycles)
		{
			const int64 RemainingCycles = State->NextLowDemandCycles - Cycles;
			const double WaitSeconds    = double(RemainingCycles) * FPlatformTime::GetSecondsPerCycle64();
#if !UE_BUILD_SHIPPING
			State->DebugInfo.DelayReasonMsg = TEXT("low urgency, no trickle writes");
#endif // !UE_BUILD_SHIPPING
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
		// cap in double before the cast, as a burst rate over a long ops interval can exceed uint32.
		// Round, since an interval set by MaxBytes / WriteRate can multiply back to just under MaxBytes.
		WriteAllowance = uint32(FMath::Min(double(WriteAllowance), FMath::RoundToDouble(WriteRate * WriteIntervalSeconds)));
	}
	if (bByteLimited)
	{
		WriteAllowance = FMath::Min(WriteAllowance, uint32(FMath::Min(Info.BytesRemaining, uint64(MAX_uint32))));
	}

	// early out if there's nothing to write
	if (WriteAllowance == 0)
	{
#if !UE_BUILD_SHIPPING
		State->DebugInfo.DelayReasonMsg = TEXT("rate yields zero this interval");
#endif // !UE_BUILD_SHIPPING
		Result.DeferMs = GetMinWaitMs();
		return Result;
	}

	// if our computed allowance is too small, wait until we will be able to offer more
	if (MinBytes > 0 && WriteAllowance < MinBytes)
	{
#if !UE_BUILD_SHIPPING
		State->DebugInfo.DelayReasonMsg = TEXT("below caller min write size");
#endif // !UE_BUILD_SHIPPING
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

	UE_LOGF(LogPlatformWriteMonitor, Verbose, "TryBeginWrite (%ls). %.2f MiB pending, allowance is %.2f MiB, next write in %.2fs", *State->Name, double(MaxBytes) / MiB, double(WriteAllowance) / MiB, WriteIntervalSeconds);
	State->LastBytesPerSec   = WriteRate;
	State->LastOpsPerMin     = OpsRate;

#if !UE_BUILD_SHIPPING
	State->DebugInfo.DelayReasonMsg    = nullptr;
	State->DebugInfo.LastBytesPerSec   = WriteRate;
	State->DebugInfo.LastOpsPerMin     = OpsRate;
	State->DebugInfo.LastUrgency       = State->Urgency;
	State->DebugInfo.LastWriteSeconds  = (float)FPlatformTime::Seconds();
	State->DebugInfo.NextAllowedCycles = State->NextAllowedCycles;
#endif // !UE_BUILD_SHIPPING

	Result.AllowedBytes = WriteAllowance;
	return Result;
}


#if !UE_BUILD_SHIPPING
void FPlatformWriteMonitorModule::AccumulateMinuteSamples(FMinuteHistory& Buckets, uint32 BytesWritten, uint32 OpsWritten)
{
	const int64 MinuteIndex = int64((FPlatformTime::Seconds() - GStartTime) / 60.0);

	if (Buckets.Num() == 0 || Buckets.Last().MinuteIndex != MinuteIndex)
	{
		const int64 PreviousMinuteIndex = Buckets.Num() > 0 ? Buckets.Last().MinuteIndex : MinuteIndex;
		const int64 GapMinutes = Buckets.Num() > 0 ? FMath::Max<int64>(0, MinuteIndex - PreviousMinuteIndex - 1) : 0;
		for (int64 Skipped = 0; Skipped < GapMinutes; ++Skipped)
		{
			Buckets.Add(FMinuteSample{ PreviousMinuteIndex + 1 + Skipped, 0, 0 });
		}
		Buckets.Add(FMinuteSample{ MinuteIndex, 0, 0 });

		while (Buckets.Num() > DebugHistoryMinutes)
		{
			Buckets.RemoveAt(0);
		}
	}

	FMinuteSample& Bucket = Buckets.Last();
	Bucket.BytesWritten += BytesWritten;
	Bucket.OpsCount     += OpsWritten;
}
#endif // !UE_BUILD_SHIPPING


uint32 FPlatformWriteMonitorModule::EndWrite(const FSubscriberHandle& Handle, uint32 ActualBytesWritten, uint32 AdditionalBytesWritten)
{
	FScopeLock Lock(&SubscribersLock);
	TSharedPtr<FWriteSubscriberState>* StatePtr = Subscribers.Find(Handle);
	if (!StatePtr || !(*StatePtr)->bIsRegistered)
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

#if !UE_BUILD_SHIPPING
	State->DebugInfo.LastWrittenBytes = ActualBytesWritten;
	AccumulateMinuteSamples(State->DebugInfo.PerMinuteHistory, ActualBytesWritten, RevisedEstimatedOps);
#endif // !UE_BUILD_SHIPPING

	const FPlatformWriteInfo Info = GetLatestWriteInfo();
	const double ActualIntervalSeconds = ComputeWriteIntervalSeconds(Info, State->LastBytesPerSec, State->LastOpsPerMin, RevisedEstimatedOps, ActualBytesWritten);
	const uint32 ActualIntervalMs      = uint32(FMath::Min(ActualIntervalSeconds * 1000.0, double(MAX_uint32)));

	const int64 Cycles = FPlatformTime::Cycles64();

	// correct the gate if actuals consumed more time than the estimate set in TryBeginWrite
	if (ActualIntervalSeconds > 0.0)
	{
		const int64 ActualIntervalCycles = int64(FPlatformTime::SecondsToCycles64(ActualIntervalSeconds));
		State->NextAllowedCycles = FMath::Max(State->NextAllowedCycles, Cycles + ActualIntervalCycles);
#if !UE_BUILD_SHIPPING
		State->DebugInfo.NextAllowedCycles = State->NextAllowedCycles;
#endif // !UE_BUILD_SHIPPING
	}

	uint32 RemainingMs = 0;
	if (State->NextAllowedCycles > Cycles)
	{
		const int64 RemainingCycles = State->NextAllowedCycles - Cycles;
		RemainingMs = uint32(FMath::Min(double(RemainingCycles) * FPlatformTime::GetSecondsPerCycle64() * 1000.0, double(MAX_uint32)));
	}

	return FMath::Max(ActualIntervalMs, RemainingMs);
}




IMPLEMENT_MODULE(FPlatformWriteMonitorModule, PlatformWriteMonitor);
