// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Logging/LogCategory.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTraceQuery, Log, All);

/**
 * Options parsed from the command line that control which trace events are decoded
 * and how the JSONL output is filtered and formatted.
 */
struct FTraceQueryOptions
{
	FString InputFile;

	// Filter by logger name (e.g., "Stats", "Counters", "CpuProfiler")
	FString Logger;

	// Filter by event name pattern (* wildcard)
	FString EventPattern;

	// Filter counters by name substring (matches both Stats-sourced and Counters-channel events)
	FString CounterFilter;

	// Filter CPU profiler scopes by name substring
	FString TimerFilter;

	// Only emit events after this time (seconds)
	double StartTime = -1.0;

	// Only emit events before this time (seconds)
	double EndTime = -1.0;

	// Print event type summary to stdout, then exit
	bool bSummaryOnly = false;

	// Whether to include specific loggers (derived from -logger and filter flags)
	bool bWantStats = true;
	bool bWantCounters = true;
	bool bWantCpuProfiler = true;  // Enabled by default — cycle stats live in CpuProfiler
	bool bWantAllEvents = false;

	void ResolveLoggerFlags()
	{
		if (!Logger.IsEmpty())
		{
			// If a specific logger is requested, only enable that one
			bWantStats = Logger.Equals(TEXT("Stats"), ESearchCase::IgnoreCase);
			bWantCounters = Logger.Equals(TEXT("Counters"), ESearchCase::IgnoreCase);
			bWantCpuProfiler = Logger.Equals(TEXT("CpuProfiler"), ESearchCase::IgnoreCase);
			bWantAllEvents = Logger.Equals(TEXT("*"), ESearchCase::IgnoreCase);

			// -logger=Stats should also enable CpuProfiler since cycle stats are there
			if (bWantStats)
			{
				bWantCpuProfiler = true;
			}
		}

		// -counter filter implies we want both Stats batches AND Counters channel
		if (!CounterFilter.IsEmpty())
		{
			bWantStats = true;
			bWantCounters = true;
		}

		// -timers filter implies we want CpuProfiler
		if (!TimerFilter.IsEmpty())
		{
			bWantCpuProfiler = true;
		}
	}
};
