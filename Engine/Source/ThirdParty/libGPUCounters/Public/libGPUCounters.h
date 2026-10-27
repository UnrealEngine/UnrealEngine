// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// C only wrapper to avoid C++ ABI issues between different NDK's

#include <stdint.h>

#if !defined(_MSC_VER)
    #define LIBGPUCOUNTERS_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
enum class libGPUCountersLogLevel : uint8_t
{
	Log = 0,
	Error = 1
};
#endif

typedef void (*libGPUCountersLogCallback)(uint8_t Level, const char* Message);

extern "C"
{
	void LIBGPUCOUNTERS_API libGPUCountersInit(libGPUCountersLogCallback Callback);
	void LIBGPUCOUNTERS_API libGPUCountersUpdate();
	void LIBGPUCOUNTERS_API libGPUCountersLog();

	// Counter set: a fixed list of raw Mali counters (cycles, counts, bytes), those the GPU supports. Every sample
	// (libGPUCountersUpdate, libGPUCountersLog) adds its delta to a running total per counter.
	int32_t LIBGPUCOUNTERS_API libGPUCountersGetCounterCount();
	const char* LIBGPUCOUNTERS_API libGPUCountersGetCounterName(int32_t Index);	// hwcpipe counter id, e.g. "MaliFragActiveCy"
	// Copies the running totals as of the last libGPUCountersUpdate; does not sample. Returns the number of values written,
	// or -1 if sampling is not available or the last update failed. Thread-safe.
	int32_t LIBGPUCOUNTERS_API libGPUCountersGetTotals(double* OutTotals, int32_t MaxValues);
}
