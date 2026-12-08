// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	WasmProcess.cpp: Wasm implementations of Process functions
=============================================================================*/

#include "WasmPlatformProcess.h"
#ifdef __EMSCRIPTEN_PTHREADS__
#include <unistd.h>
#include <sys/time.h>
#include <emscripten/threading.h>
#include "HAL/PThreadEvent.h"
#endif
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreStats.h"
#include "Misc/App.h"
#include "Misc/SingleThreadEvent.h"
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
#ifdef __EMSCRIPTEN_PTHREADS__
	if (!emscripten_is_main_browser_thread())
	{
		emscripten_thread_sleep((uint32)(Seconds * 1000));
	}
#else
	printf("Sleeping is not pthreads, skipping:\n");
#endif
}

void FWasmPlatformProcess::SleepInfinite()
{
	while (true)
	{
		// stop this thread forever
#ifdef __EMSCRIPTEN_PTHREADS__
		if (!emscripten_is_main_browser_thread())
		{
			EM_ASM({ console.log("FWasmPlatformProcess::SleepInfinite()"); });
			usleep(0xFFFFFFFF);
		}
#else
		EM_ASM({
			console.log("FWasmPlatformProcess::SleepInfinite()");
			calling_a_function_that_does_not_exist_in_javascript_will__stop__the_thread_forever();
			}); // =)
#endif
	}
}

#include "WasmPlatformRunnableThread.h"

FRunnableThread* FWasmPlatformProcess::CreateRunnableThread()
{
#ifdef __EMSCRIPTEN_PTHREADS__
	return new FWasmRunnablePThread();
#else
	return new FWasmRunnableThread();
#endif
}

class FEvent* FWasmPlatformProcess::CreateSynchEvent( bool bIsManualReset /*= 0*/ )
{
#ifdef __EMSCRIPTEN_PTHREADS__
	bool bIsMultithread = FPlatformProcess::SupportsMultithreading();
#else
	bool bIsMultithread = false;
#endif

	// Allocate the new object
	FEvent* Event = NULL;
#ifdef __EMSCRIPTEN_PTHREADS__
	if (bIsMultithread)
	{
		Event = new FPThreadEvent();
	}
	else
#endif
	{
		// Fake event object.
		Event = new FSingleThreadEvent();
	}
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
#ifdef __EMSCRIPTEN_PTHREADS__
	// TODO: EMSCRITPEN_TOOLCHAIN_UPGRADE_CHECK - cache this when multi-threaded ASMFS is live
	bool bEnableMultithreading = EM_ASM_INT({
		if ( ENVIRONMENT_IS_WORKER )
		{	// worker threads do not have access to emscripten's Module object
			return true; // but, if here in UE4 -- this is a "worker thread"
		}
		return Module['UE4_MultiThreaded'];
	});
	if ( bEnableMultithreading )
	{	// if here, browser supports SharedArrayBuffer, allow project to override this
		GConfig->GetBool(TEXT("/Script/WasmPlatformEditor.WasmTargetSettings"), TEXT("EnableMultithreading"), bEnableMultithreading, GEngineIni);
	}
	return bEnableMultithreading;
#else
	return false;
#endif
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
