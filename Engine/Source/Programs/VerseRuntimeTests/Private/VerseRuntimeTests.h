// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM.h"
#include "AutoRTFM/Defines.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ISolarisIde.h"
#include "UObject/GarbageCollection.h"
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
