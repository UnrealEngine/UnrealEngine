// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM.h"
#include "AutoRTFM/Defines.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ISolarisIde.h"
#include "UObject/GarbageCollection.h"
#include "UObject/ReachabilityAnalysis.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMContext.h"

namespace VerseRuntimeTestsCpp
{
// Global configuration for this utility
struct FConfig
{
	TOptional<TSharedRef<ISolIdeSourceProject>> MaybeSourceProject;
};

extern const FConfig& GetConfig();

// Acquire/release a VM context for the current thread without changing the FrankenGC mode.
AUTORTFM_DISABLE inline void EnterVMContext()
{
#if WITH_VERSE_VM
	Verse::FIOContext Context = Verse::FIOContext::CreateForManualStackScanning();
	Context.AcquireAccessForManualStackScanning();
#endif
}

AUTORTFM_DISABLE inline void ExitVMContext()
{
#if WITH_VERSE_VM
	Verse::FRunningContext RunningContext = Verse::FRunningContextPromise{};
	Verse::FIOContext Context = RunningContext.RelinquishAccessForManualStackScanning();
	Context.ReleaseForManualStackScanning();
#endif
}

AUTORTFM_DISABLE inline void EnterFrankenGCContext()
{
	EnterVMContext();
#if WITH_VERSE_VM
	UE::GC::EnableFrankenGCMode(true);
#endif
}

AUTORTFM_DISABLE void ResetGlobalProgramAndExitFrankenGCContext();

// Run a full collection from outside the VM, with no VM context held by this thread.
AUTORTFM_DISABLE inline void CollectGarbageOutsideVM()
{
	EnterVMContext();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	ExitVMContext();
}

// Continues a time-sliced collection the way the engine tick does (see UEngine::ConditionalCollectGarbage) until its
// reachability analysis and purge are done, running BetweenSlices (mutator work) before each tick.
// Returns the number of reachability slices.
template <typename BetweenSlicesType>
AUTORTFM_DISABLE int32 ContinueIncrementalCollection(BetweenSlicesType&& BetweenSlices)
{
	int32 NumSlices = 0;
	while (IsIncrementalReachabilityAnalysisPending() || IsIncrementalPurgePending())
	{
		BetweenSlices();
		if (IsIncrementalReachabilityAnalysisPending())
		{
			PerformIncrementalReachabilityAnalysis(GetReachabilityAnalysisTimeLimit());
			++NumSlices;
		}
		else
		{
			IncrementalPurgeGarbage(true);
		}
	}
	return NumSlices;
}

// Starts a collection that is not a full purge and continues it to the end of its reachability analysis.
// Returns the number of slices after the one in CollectGarbage.
template <typename BetweenSlicesType>
AUTORTFM_DISABLE int32 CollectGarbageIncrementally(BetweenSlicesType&& BetweenSlices)
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, false);
	return ContinueIncrementalCollection(BetweenSlices);
}

AUTORTFM_DISABLE inline int32 CollectGarbageIncrementally()
{
	return CollectGarbageIncrementally([] {});
}

// Yield until the predicate holds, and fail the test process if it does not hold within the timeout.
// Call it without heap access, for example inside RelinquishAccess, so that other threads can reach a safepoint.
template <typename PredicateType>
AUTORTFM_DISABLE void SpinUntil(PredicateType&& Predicate, const TCHAR* Description, double TimeoutSeconds = 30.0)
{
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	while (!Predicate())
	{
		checkf(FPlatformTime::Seconds() < Deadline, TEXT("Timed out waiting for: %s"), Description);
		FPlatformProcess::YieldThread();
	}
}

// Temporarily changes the AutoRTFM retry mode for the lifetime of this object.
struct FScopedRetryMode
{
	explicit FScopedRetryMode(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState NewRetry)
		: OldRetry(AutoRTFM::ForTheRuntime::GetRetryTransaction())
	{
		AutoRTFM::ForTheRuntime::SetRetryTransaction(NewRetry);
	}

	~FScopedRetryMode()
	{
		AutoRTFM::ForTheRuntime::SetRetryTransaction(OldRetry);
	}

	AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState OldRetry;
};
} // namespace VerseRuntimeTestsCpp
