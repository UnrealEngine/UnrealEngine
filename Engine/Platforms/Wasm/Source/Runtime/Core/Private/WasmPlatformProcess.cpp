// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	WasmProcess.cpp: Wasm implementations of Process functions
=============================================================================*/

#include "WasmPlatformProcess.h"
#include <unistd.h>
#include <sys/time.h>
#include <emscripten/threading.h>
#include "HAL/PThreadEvent.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreStats.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Stats/ThreadIdleStats.h"

#include <emscripten/emscripten.h>

const TCHAR* FWasmPlatformProcess::ComputerName()
{
	return TEXT("Browser");
}

const TCHAR* FWasmPlatformProcess::BaseDir()
{
	return TEXT("");
}

DECLARE_CYCLE_STAT(TEXT("CPU Stall - WasmSleep"),STAT_WasmSleep,STATGROUP_CPUStalls);

void FWasmPlatformProcess::Sleep( float Seconds )
{
	SCOPE_CYCLE_COUNTER(STAT_WasmSleep);
	UE::Stats::FThreadIdleStats::FScopeIdle Scope;
	SleepNoStats(Seconds);
}

void FWasmPlatformProcess::SleepNoStats(float Seconds)
{
	// The browser main thread must not block
	if (!emscripten_is_main_browser_thread())
	{
		emscripten_thread_sleep((uint32)(Seconds * 1000));
	}
}

void FWasmPlatformProcess::YieldCycles(uint64 Cycles)
{
	for (uint64 Index = 0; Index < Cycles; ++Index)
	{
		// A volatile read of the counter, so the spin is not optimized away
		(void)*static_cast<volatile uint64*>(&Index);
	}
}

void FWasmPlatformProcess::SleepInfinite()
{
	while (true)
	{
		// stop this thread forever
		if (!emscripten_is_main_browser_thread())
		{
			EM_ASM({ console.log("FWasmPlatformProcess::SleepInfinite()"); });
			usleep(0xFFFFFFFF);
		}
	}
}

#include "WasmPlatformRunnableThread.h"

FRunnableThread* FWasmPlatformProcess::CreateRunnableThread()
{
	return new FWasmRunnablePThread();
}

class FEvent* FWasmPlatformProcess::CreateSynchEvent( bool bIsManualReset /*= 0*/ )
{
	// Real events even with -nothreading: the game thread is a pthread that waits on the browser main thread
	FEvent* Event = new FPThreadEvent();
	// If the internal create fails, delete the instance and return NULL
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (!Event->Create(bIsManualReset))
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{
		delete Event;
		Event = NULL;
	}
	return Event;
}

bool FWasmPlatformProcess::SupportsMultithreading()
{
	// -nothreading, not GConfig: events are created while the config system holds its own lock
	return FGenericPlatformProcess::SupportsMultithreading();
}

void FWasmPlatformProcess::LaunchURL(const TCHAR* URL, const TCHAR* Parms, FString* Error)
{
	if (FCoreDelegates::ShouldLaunchUrl.IsBound() && !FCoreDelegates::ShouldLaunchUrl.Execute(URL))
	{
		if (Error)
		{
			*Error = TEXT("LaunchURL cancelled by delegate");
		}
		return;
	}

	auto TmpURL = StringCast<ANSICHAR>(URL);
	MAIN_THREAD_EM_ASM({var InUrl = UTF8ToString($0); console.log("Opening "+InUrl); window.open(InUrl);}, (ANSICHAR*)TmpURL.Get());
}

const TCHAR* FWasmPlatformProcess::ExecutableName(bool bRemoveExtension)
{
	return FApp::GetProjectName();
}
