// Copyright Epic Games, Inc. All Rights Reserved.
// w161: time from emscripten_get_now() (milliseconds, microsecond resolution when the page is cross-origin isolated).

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformTime.h"
#include <emscripten/emscripten.h>
#include <time.h> // IWYU pragma: export

struct FWasmPlatformTime : public FGenericPlatformTime
{
	static CORE_API double InitTiming();

	static inline double Seconds()
	{
		return emscripten_get_now() * 0.001;
	}

	static inline uint32 Cycles()
	{
		return static_cast<uint32>(static_cast<uint64>(emscripten_get_now() * 1000.0));
	}

	/** Microseconds (SecondsPerCycle64 is 1e-6) */
	static inline uint64 Cycles64()
	{
		return static_cast<uint64>(emscripten_get_now() * 1000.0);
	}
};

typedef FWasmPlatformTime FPlatformTime;
