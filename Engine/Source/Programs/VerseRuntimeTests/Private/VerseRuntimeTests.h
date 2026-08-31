// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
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

AUTORTFM_DISABLE inline void ExitFrankenGCContext()
{
#if WITH_VERSE_VM
	UE::GC::EnableFrankenGCMode(false);
#endif
	ExitVMContext();
}
} // namespace VerseRuntimeTestsCpp
