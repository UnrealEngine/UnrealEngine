// Copyright Epic Games, Inc. All Rights Reserved.

#include "DiskCacheGovernor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IO/IoStoreOnDemand.h" 
#include "Misc/ScopeExit.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Statistics.h"
#include "Modules/ModuleManager.h"
#include "PlatformWriteMonitorModule.h"

float GIasCacheSuspendTimeoutFactor = 0.0f;
static FAutoConsoleVariableRef CVar_IasCacheSuspendTimeoutFactor(
	TEXT("ias.CacheSuspendTimeoutFactor"),
	GIasCacheSuspendTimeoutFactor,
	TEXT("Factor between 0 - 1 for adjusting the streaming cache suspend timeout"));

namespace UE::IoStore
{
////////////////////////////////////////////////////////////////////////////////
TUniquePtr<IDiskCacheGovernor> IDiskCacheGovernor::MakeDiskCacheGovernor()
{
	bool bUsePlatformWriteMonitor = false;
	GConfig->GetBool(TEXT("Ias"), TEXT("FileCache.UsePlatformWriteMonitor"), bUsePlatformWriteMonitor, GEngineIni);

	if (bUsePlatformWriteMonitor)
	{
		IPlatformWriteMonitorModule* PlatformWriteMonitor = FModuleManager::LoadModulePtr<IPlatformWriteMonitorModule>("PlatformWriteMonitor");
		if (PlatformWriteMonitor != nullptr && PlatformWriteMonitor->GetProvider() != nullptr)
		{
			return MakeUnique<FPlatformWriteMonitorGovernor>();
		}
	}

	return MakeUnique<FDiskCacheGovernor>();
}

////////////////////////////////////////////////////////////////////////////////
FDiskCacheGovernor::FDiskCacheGovernor()
{
	FConfig Cfg;
	ConfigureStreamingCache(Cfg);
}

////////////////////////////////////////////////////////////////////////////////
void FDiskCacheGovernor::ConfigureStreamingCache(const IDiskCacheGovernor::FConfig& Config)
{
	Configure(StreamingCacheState, Config);
}

////////////////////////////////////////////////////////////////////////////////
int32 FDiskCacheGovernor::TryBeginWriteToStreamingCache(uint32 DemandPercent)
{
	return TryBeginWrite(StreamingCacheState, DemandPercent);
}

////////////////////////////////////////////////////////////////////////////////
int32 FDiskCacheGovernor::EndWriteToStreamingCache(uint32 UnusedAllowance)
{
	return EndWrite(StreamingCacheState, UnusedAllowance);
}

////////////////////////////////////////////////////////////////////////////////
void FDiskCacheGovernor::Configure(FDiskCacheGovernor::FCacheState& CacheState, const IDiskCacheGovernor::FConfig& Config)
{
	const int64 CycleFreq		= int64(1.0 / FPlatformTime::GetSecondsPerCycle64());
	const FAllowance& Allowance	= Config.Allowance;
	CacheState.Demand			= Config.Demand;

	ON_SCOPE_EXIT
	{
		UE_LOGF(LogIoStoreOnDemand, Log, "Streaming cache write limits, BytesPerPeriod=%u, OpsPerPeriod=%u, Period=%us, Factor=%.2f, BytesPerOp=%u, OpInterval=%ums, MaxOps=%u",
			Allowance.Bytes, Allowance.Ops, Allowance.Seconds, GIasCacheSuspendTimeoutFactor,
			CacheState.OpAllowance, uint32(FPlatformTime::ToMilliseconds64(CacheState.OpInterval)), CacheState.MaxOpCount);
	};

	if (Config.CommitBufferSize == 0)
	{
		CacheState.OpAllowance	= Allowance.Bytes / Allowance.Ops;
		CacheState.OpInterval	= (CycleFreq * Allowance.Seconds) / Allowance.Ops;
		CacheState.MaxOpCount	= 4;
		return;
	}

	// A small commit buffer will make us op bound
	if (uint32 CommitWidth = Config.CommitBufferSize * Allowance.Ops; CommitWidth < Allowance.Bytes)
	{
		CacheState.OpAllowance	= Config.CommitBufferSize;
		CacheState.OpInterval	= (Allowance.Seconds * CycleFreq * 3) / Allowance.Ops;
		CacheState.MaxOpCount	= 1;
		return;
	}

	// Allowance bound.
	const int32 BlockCount		= FMath::Max<int32>(1, Allowance.Bytes / Config.CommitBufferSize);
	const int32 CommitOpCost	= BlockCount * 3;
	CacheState.MaxOpCount		= (Allowance.Ops - CommitOpCost) / BlockCount;
	CacheState.OpAllowance		= Config.CommitBufferSize / CacheState.MaxOpCount;
	CacheState.OpInterval		= (Allowance.Seconds * CycleFreq) / (BlockCount * (CacheState.MaxOpCount - 1));
	CacheState.State			= FCacheState::EState::Waiting;
}

////////////////////////////////////////////////////////////////////////////////
int32 FDiskCacheGovernor::TryBeginWrite(FDiskCacheGovernor::FCacheState& CacheState, uint32 DemandPercent, int64 Cycles)
{
	int64 Interval = CacheState.OpInterval;
	Interval >>= int32(DemandPercent >= CacheState.Demand.Boost);
	Interval >>= int32(DemandPercent >= CacheState.Demand.SuperBoost);
	Interval <<= int32(DemandPercent <= CacheState.Demand.Threshold);

	const int64 Delta = Cycles - CacheState.PrevCycles;
	bool bNotYet = (Delta < Interval);

	// Calculate how much time we are into the shortest poll interval
	int64 Remainder = Delta;
	Interval = GetMaxWaitCycles(CacheState);
	for (; Remainder > Interval; Remainder -= Interval);

	if (bNotYet)
	{
		// We haven't hit the current interval length but might be drawn in if
		// demand increases. So we return a wait that takes us to that.
		return int32(Remainder - Interval);
	}

	// PrevCycles is adjusted so we do not lose any left over time
	CacheState.PrevCycles = Cycles - Remainder;
	CacheState.OpCount++;

	return CacheState.OpAllowance + CacheState.RunOff;
}

////////////////////////////////////////////////////////////////////////////////
int32 FDiskCacheGovernor::TryBeginWrite(FDiskCacheGovernor::FCacheState& CacheState, uint32 DemandPercent)
{
	// A return of >=0 is the allowance of bytes that can be read. Otherwise the
	// value is number of cycles to wait until allowance may be ready.

	if (CacheState.State == FCacheState::EState::Rolling)
	{
		const int64 Cycles = FPlatformTime::Cycles64();
		return TryBeginWrite(CacheState, DemandPercent, Cycles);
	}

	// Check if the cache has been suspended
	if (int64 CyclesSuspended = CacheState.CyclesSuspended.load(std::memory_order_relaxed); CyclesSuspended > 0)
	{
		const int64 Cycles		= FPlatformTime::Cycles64();
		const int64 Delta		= Cycles - CacheState.PrevCycles;
		const int64 Remainder	= CyclesSuspended - Delta;
		const int64 Consumed	= Remainder >= 0 ? Delta : CyclesSuspended;
		CacheState.PrevCycles	= Cycles;

		check(Consumed >= 0);
		CacheState.CyclesSuspended.fetch_sub(Consumed);
		FOnDemandIoBackendStats::Get()->OnCacheSuspended(
			FPlatformTime::ToSeconds64(CacheState.CyclesSuspended.load(std::memory_order_relaxed)));

		if (Remainder > 0)
		{
			return 0 - FMath::Min(int32(Remainder), GetMaxWaitCycles(CacheState));
		}
	}

	// Wait until the demand gets above this threshold
	if (DemandPercent < CacheState.Demand.Threshold)
	{
		return 0 - GetMaxWaitCycles(CacheState);
	}

	CacheState.State		= FCacheState::EState::Rolling;
	CacheState.PrevCycles	= FPlatformTime::Cycles64();
	CacheState.OpCount		= 1;
	CacheState.RunOff		= 0;

	return CacheState.OpAllowance;
}

////////////////////////////////////////////////////////////////////////////////
int32 FDiskCacheGovernor::EndWrite(FDiskCacheGovernor::FCacheState& CacheState, uint32 UnusedAllowance)
{
	CacheState.RunOff = UnusedAllowance;

	// Suspend writing if we have exceeded the max op count or if the install cache has been flushed to disk
	if (CacheState.OpCount >= CacheState.MaxOpCount || CacheState.CyclesSuspended.load(std::memory_order_relaxed) > 0)
	{
		CacheState.State = FCacheState::EState::Waiting;
		return 0 - GetMaxWaitCycles(CacheState);
	}

	return GetMaxWaitCycles(CacheState);
}

////////////////////////////////////////////////////////////////////////////////
int32 FDiskCacheGovernor::GetMaxWaitCycles(FDiskCacheGovernor::FCacheState& CacheState)
{
	// ">> 2" so we check at four times the speed in case of a S.U.P.E.R BOOST
	return int32(CacheState.OpInterval >> 2);
}

////////////////////////////////////////////////////////////////////////////////
void FDiskCacheGovernor::OnInstallCacheFlushed(uint64 ByteCount, uint32 OpCount_Unused)
{
	const double Factor = FMath::Max(0.0, FMath::Min(1.0, double(GIasCacheSuspendTimeoutFactor)));
	if (ByteCount == 0 || Factor <= 0.0 || StreamingCacheState.OpAllowance == 0)
	{
		return;
	}

	// Suspend the streaming cache by computing the number of cycles to wait before the next write
	const double Ops			= double(ByteCount) / double(StreamingCacheState.OpAllowance);
	const double CyclesPerOp	= double(StreamingCacheState.OpInterval);

	if (int64 Cycles = int64(Ops * CyclesPerOp * Factor); Cycles > 0)
	{
		StreamingCacheState.CyclesSuspended.fetch_add(Cycles);
	}
}

////////////////////////////////////////////////////////////////////////////////
void FPlatformWriteMonitorGovernor::ConfigureStreamingCache(const FConfig& InConfig)
{
	Demand            = InConfig.Demand;
	CommitBufferSize  = InConfig.CommitBufferSize;
	MaxOpsBeforeFlush = FMath::Max(1u, InConfig.Allowance.Ops / 4u); // 4 = flush cost in ops (see UpdateCache in JournaledCache.cpp)
	OpCount           = 0;
	NextAllowedCycles = 0;

	UE_LOGF(LogIoStoreOnDemand, Log, "Streaming cache write limits driven by PlatformWriteMonitor, MaxOpsBeforeFlush=%u", MaxOpsBeforeFlush);
}

////////////////////////////////////////////////////////////////////////////////
double FPlatformWriteMonitorGovernor::GetCappedDeltaTime()
{
	return FMath::Min(FApp::GetDeltaTime(), 1.0 / 15.0); // max delta 15fps to avoid large ticks
}

////////////////////////////////////////////////////////////////////////////////
int32 FPlatformWriteMonitorGovernor::GetMaxWaitCycles()
{
	// @todo: need to add some sort of 'cool-off' time in FPlatformWriteInfo as it is likely to be platform-specific
	return int32(FMath::Min(FPlatformTime::SecondsToCycles64(5.0), uint64(MAX_int32)));
}

////////////////////////////////////////////////////////////////////////////////
int32 FPlatformWriteMonitorGovernor::TryBeginWriteToStreamingCache(uint32 InDemandPercent)
{
	const FPlatformWriteInfo& Info = IPlatformWriteMonitorModule::Get().GetLatestWriteInfo();

	// if we hit the limits then retry later (panic mode)
	if ( (Info.ByteLimit > 0 && Info.BytesRemaining == 0) ||
		 (Info.OpsLimit > 0 && Info.OpsRemaining == 0) )
	{
		return -GetMaxWaitCycles();
	}

	// honor the interval computed during the previous write
	const int64 Cycles = FPlatformTime::Cycles64();
	if (Cycles < NextAllowedCycles)
	{
		const int64 RemainingCycles = NextAllowedCycles - Cycles;
		return int32(-FMath::Min(RemainingCycles, int64(MAX_int32)));
	}

	// calculate the write rate
	uint64 WriteRate = 0;
	if (Info.ByteLimit > 0)
	{
		WriteRate = Info.AdvisedWriteRate;
		if (InDemandPercent >= Demand.SuperBoost && Info.MaxWriteRate > 0 && Info.MaxWriteRate != MAX_uint64)
		{
			WriteRate = Info.MaxWriteRate; // increase the write rate under very high cache pressure ("super boost")
		}
	}

	// compute the next write interval to honor the op limit
	double WriteIntervalSeconds = GetCappedDeltaTime();
	if (Info.OpsLimit > 0 && Info.AdvisedOpsRate > 0)
	{
		const double SecondsPerOp = 60.0 / double(Info.AdvisedOpsRate);
		WriteIntervalSeconds = FMath::Max(WriteIntervalSeconds, SecondsPerOp);

		if (Info.ByteLimit > 0 && CommitBufferSize > 0)
		{
			// batch multiple op-intervals so each write fills a full commit buffer without over-spending the byte budget
			const double CommitBudgetRatio = double(CommitBufferSize) * Info.OpsLimit / double(Info.ByteLimit);
			const double OpsPerCommit = FMath::Max(1.0, FMath::CeilToDouble(CommitBudgetRatio));
			WriteIntervalSeconds = FMath::Max(WriteIntervalSeconds, SecondsPerOp * OpsPerCommit);
		}
	}

	// compute the write allowance to honor the byte limit
	uint64 WriteAllowance = uint64(MAX_int32);
	if (WriteRate > 0 && WriteRate != MAX_uint64)
	{
		WriteAllowance = FMath::Min(WriteAllowance, uint64(double(WriteRate) * WriteIntervalSeconds));
	}
	if (Info.ByteLimit > 0)
	{
		WriteAllowance = FMath::Min(WriteAllowance, Info.BytesRemaining);
	}

	// finish up
	OpCount++;
	NextAllowedCycles = Cycles + int64(FPlatformTime::SecondsToCycles64(WriteIntervalSeconds));

	UE_LOGF(LogIoStoreOnDemand, Verbose, "PlatformWriteMonitorGovernor. Demand=%u%%  Op=%u/%u  Rate=%.3fMiB/s  Interval=%.2fms  -> Allowance=%llu bytes", InDemandPercent, OpCount, MaxOpsBeforeFlush, double(WriteRate) / (1024.0 * 1024.0), WriteIntervalSeconds * 1000.0, WriteAllowance);
	return int32(WriteAllowance);
}

////////////////////////////////////////////////////////////////////////////////
int32 FPlatformWriteMonitorGovernor::EndWriteToStreamingCache(uint32 /*InUnusedAllowance*/)
{
	const uint64 DeltaCycles = FPlatformTime::SecondsToCycles64(GetCappedDeltaTime());
	const int32 WaitCycles  = int32(FMath::Min(DeltaCycles, uint64(MAX_int32)));

	if (OpCount >= MaxOpsBeforeFlush)
	{
		OpCount = 0;
		return -WaitCycles; // negative value means "flush the cache"
	}
	else
	{
		return WaitCycles;
	}
}

} // namespace UE::IoStore
