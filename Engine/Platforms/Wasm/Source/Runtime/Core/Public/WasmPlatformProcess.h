// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


/*=============================================================================================
	WasmProcess.h: KickStart platform Process functions
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformProcess.h"

/** Dummy process handle for platforms that use generic implementation. */
struct FProcHandle : public TProcHandle<void*, nullptr>
{
public:
	/** Default constructor. */
	constexpr FProcHandle()
		: TProcHandle()
	{}

	/** Initialization constructor. */
	inline explicit FProcHandle( HandleType Other )
		: TProcHandle( Other )
	{}
};

/**
 * Wasm implementation of the Process OS functions
 **/
struct CORE_API FWasmPlatformProcess : public FGenericPlatformProcess
{
	static const TCHAR* ComputerName();
	static const TCHAR* BaseDir();
	static void Sleep(float Seconds);
	static void SleepNoStats(float Seconds);
	/** WebAssembly has no pause or yield instruction, so spin-waits just count down */
	static void YieldCycles(uint64 Cycles);
	[[noreturn]] static void SleepInfinite();
	static class FEvent* CreateSynchEvent(bool bIsManualReset = 0);
	static class FRunnableThread* CreateRunnableThread();
	static bool SupportsMultithreading();
	static void LaunchURL( const TCHAR* URL, const TCHAR* Parms, FString* Error );
	static const TCHAR* ExecutableName(bool bRemoveExtension = true);
	static bool SkipWaitForStats()
	{
 		// CreateTask() is still crashing on Wasm for both single threaded and multi threaded builds
		// TODO: check back after WASM w/multi-threading is in.... and try FPlatformProcess::SupportsMultithreading() again
		return true;
	}
};

typedef FWasmPlatformProcess FPlatformProcess;
