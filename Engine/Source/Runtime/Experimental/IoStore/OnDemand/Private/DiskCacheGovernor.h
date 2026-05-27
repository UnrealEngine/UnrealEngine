// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"
#include "Templates/UniquePtr.h"
#include <atomic>

namespace UE::IoStore
{

////////////////////////////////////////////////////////////////////////////////
class IDiskCacheGovernor
{
public:
	struct FAllowance
	{
		uint32	Bytes = 16 << 20;
		uint32	Ops = 32;
		uint32	Seconds = 60;
	};

	struct FDemand
	{
		uint8	Threshold = 30;
		uint8	Boost = 60;
		uint8	SuperBoost = 87;
	};

	struct FConfig
	{
		FAllowance	Allowance;
		FDemand		Demand;
		uint32		CommitBufferSize = 0;
	};

	virtual				~IDiskCacheGovernor() = default;
	virtual void		ConfigureStreamingCache(const FConfig& Config) = 0;
	virtual int32		TryBeginWriteToStreamingCache(uint32 DemandPercent) = 0;
	virtual int32		EndWriteToStreamingCache(uint32 UnusedAllowance) = 0;
	virtual void		OnInstallCacheFlushed(uint64 ByteCount, uint32 OpCount) = 0;

	static TUniquePtr<IDiskCacheGovernor> MakeDiskCacheGovernor();
};


////////////////////////////////////////////////////////////////////////////////
class FDiskCacheGovernor : public IDiskCacheGovernor
{
public:
			FDiskCacheGovernor();
			UE_NONCOPYABLE(FDiskCacheGovernor);

	void	ConfigureStreamingCache(const FConfig& Config) override;
	int32	TryBeginWriteToStreamingCache(uint32 DemandPercent) override;
	int32	EndWriteToStreamingCache(uint32 UnusedAllowance) override;
	void	OnInstallCacheFlushed(uint64 ByteCount, uint32 OpCount) override;

private:
	struct FCacheState;

	static void		Configure(FCacheState& CacheState, const FConfig& Config);
	static int32	TryBeginWrite(FCacheState& CacheState, uint32 DemandPercent, int64 Cycles);
	static int32	TryBeginWrite(FCacheState& CacheState, uint32 DemandPercent);
	static int32	EndWrite(struct FCacheState& CacheState, uint32 UnusedAllowance);
	static int32	GetMaxWaitCycles(FCacheState& CacheState);

	struct FCacheState
	{
		enum class EState : uint8
		{
			Waiting,
			Rolling,
		};

		int64				OpInterval = 0;
		int64				PrevCycles = 0;
		uint32				RunOff = 0;
		uint32				OpCount = 0;
		uint32				MaxOpCount = 0;
		uint32				OpAllowance = 0;
		std::atomic_int64_t	CyclesSuspended{0};
		FDemand				Demand;
		EState				State = EState::Waiting;
	};

	FCacheState StreamingCacheState;
};

////////////////////////////////////////////////////////////////////////////////
// IDiskCacheGovernor implementation that paces writes by honoring the live
// FPlatformWriteInfo budget reported by IPlatformWriteMonitorModule each frame.
//
// enable with [Ias]:FileCache.UsePlatformWriteMonitor=true
class FPlatformWriteMonitorGovernor : public IDiskCacheGovernor
{
public:
	FPlatformWriteMonitorGovernor() = default;
	UE_NONCOPYABLE(FPlatformWriteMonitorGovernor);

	void	ConfigureStreamingCache(const FConfig& InConfig) override;
	int32	TryBeginWriteToStreamingCache(uint32 InDemandPercent) override;
	int32	EndWriteToStreamingCache(uint32 InUnusedAllowance) override;
	void	OnInstallCacheFlushed(uint64 InByteCount, uint32 InOpCount) override {}

private:
	static int32  GetMaxWaitCycles();
	static double GetCappedDeltaTime();

	FDemand	Demand;
	uint32	CommitBufferSize  = 0;
	uint32	MaxOpsBeforeFlush = 1;
	uint32	OpCount           = 0;
	int64	NextAllowedCycles = 0;
};


} // namespace UE::IoStore
