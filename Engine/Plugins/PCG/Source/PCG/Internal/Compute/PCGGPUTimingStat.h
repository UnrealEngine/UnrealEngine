// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"

#if HAS_GPU_STATS && PCG_PROFILING_ENABLED

#include "Async/Future.h"
#include "GPUProfiler.h"

/** GPU stat that fulfils a TPromise<FPCGGPUTimingData> from the GPU profiler's end-of-pipe callback. Lifetime: allocate with `new` just before opening the RDG event scope,
* then pass the stat pointer to RDG_EVENT_SCOPE_IMPL, and the GPU profiler will later destroy the object after fulfilling the promise. */
struct FPCGGPUTimingStat : public UE::RHI::GPUProfiler::FGPUStat
{
	TPromise<FPCGGPUTimingData> Promise;

	FPCGGPUTimingStat(const TCHAR* InStatName, const TCHAR* InDescription, TPromise<FPCGGPUTimingData>&& InPromise)
		: FGPUStat(InStatName, InDescription, /*DrawStatsCategory=*/nullptr)
		, Promise(MoveTemp(InPromise))
	{
		bEmitToEngineStats = false;
	}

	virtual EOnTimingResultsAction OnTimingResults(UE::RHI::GPUProfiler::FQueue Queue, double BusyMs, double /*IdleMs*/, double /*WaitMs*/) override
	{
		// Each stat is only submitted to a single queue, so we ignore the queue type/index.
		// TODO: multi-GPU - for now forward timing data from first GPU only.
		if (Queue.GPU == 0)
		{
			Promise.SetValue(FPCGGPUTimingData{ .BusyMs = BusyMs });
		}
		return EOnTimingResultsAction::Delete;
	}
};

#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED
