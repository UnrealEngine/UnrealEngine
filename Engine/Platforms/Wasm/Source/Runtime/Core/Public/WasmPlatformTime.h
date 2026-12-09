// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


/*=============================================================================================
	WasmTime.h: Wasm platform Time functions
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformTime.h"
#include "WasmSystemIncludes.h"

#include <time.h>
#include <emscripten/emscripten.h>

struct CORE_API FWasmPlatformTime : public FGenericPlatformTime
{
	static double emscripten_t0;

	static double InitTiming()
	{
		emscripten_t0 = emscripten_get_now();
		SecondsPerCycle = 1.0f / 1000000.0f;
		SecondsPerCycle64 = 1.0 / 1000000.0;
		return FWasmPlatformTime::Seconds();
	}

	// for Wasm - this returns the time since startup.
	static inline double Seconds()
	{
		return (emscripten_get_now() - emscripten_t0) * 0.001;
	}

	static inline uint32 Cycles()
	{
		return (uint32)((emscripten_get_now() - emscripten_t0) * 1000.0);
	}
	static inline uint64 Cycles64()
	{
		return (uint64)((emscripten_get_now() - emscripten_t0) * 1000.0);
	}

};

typedef FWasmPlatformTime FPlatformTime;
