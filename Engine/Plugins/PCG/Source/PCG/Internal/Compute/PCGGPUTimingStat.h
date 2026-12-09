// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// Busy time summed over every queue the work ran on this frame; RDG may place compute passes on the async compute queue.
	double AccumulatedBusyMs = 0.0;

	FPCGGPUTimingStat(const TCHAR* InStatName, const TCHAR* InDescription, TPromise<FPCGGPUTimingData>&& InPromise)
		: FGPUStat(InStatName, InDescription, /*DrawStatsCategory=*/nullptr)
		, Promise(MoveTemp(InPromise))
	{
		bEmitToEngineStats = false;
	}

	// Runs after every per-queue callback for the frame, so the promise is fulfilled whichever queue reported and cannot dangle.
	virtual ~FPCGGPUTimingStat() override
	{
		Promise.SetValue(FPCGGPUTimingData{ .BusyMs = AccumulatedBusyMs });
	}

	virtual EOnTimingResultsAction OnTimingResults(UE::RHI::GPUProfiler::FQueue Queue, double BusyMs, double /*IdleMs*/, double /*WaitMs*/) override
	{
		AccumulatedBusyMs += BusyMs;

		// Per-dispatch stat; must not persist across frames.
		return EOnTimingResultsAction::Delete;
	}
};

#endif // HAS_GPU_STATS && PCG_PROFILING_ENABLED
