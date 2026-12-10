// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"

#include <atomic>

/**
 * Time budget for the test case that declares it. Stress tests check it in their loops and Benchmark() stops starting runs
 * once it is spent, so that tests bounded by an iteration count stay short in slow configurations (debug, sanitizers).
 * Without a budget in scope there is no limit.
 */
class FTestTimeBudget
{
public:
	explicit FTestTimeBudget(double Seconds)
	{
		EndTime.store(FPlatformTime::Seconds() + Seconds, std::memory_order_relaxed);
	}

	~FTestTimeBudget()
	{
		EndTime.store(TNumericLimits<double>::Max(), std::memory_order_relaxed);
	}

	FTestTimeBudget(const FTestTimeBudget&) = delete;
	FTestTimeBudget& operator=(const FTestTimeBudget&) = delete;

	static bool HasTimeLeft()
	{
		return FPlatformTime::Seconds() < EndTime.load(std::memory_order_relaxed);
	}

private:
	static inline std::atomic<double> EndTime{ TNumericLimits<double>::Max() };
};

template<uint32 NumRuns, typename TestT>
void Benchmark(const TCHAR* TestName, TestT&& TestBody)
{
	UE_LOGF(LogTemp, Log, "\n-------------------------------\n%ls", TestName);
	double MinTime = TNumericLimits<double>::Max();
	double TotalTime = 0;
	uint32 RunNo = 0;
	for (; RunNo != NumRuns && FTestTimeBudget::HasTimeLeft(); ++RunNo)
	{
		double Time = FPlatformTime::Seconds();
		TestBody();
		Time = FPlatformTime::Seconds() - Time;

		UE_LOGF(LogTemp, Log, "#%d: %f secs", RunNo, Time);

		TotalTime += Time;
		if (MinTime > Time)
		{
			MinTime = Time;
		}
	}
	if (RunNo == 0)
	{
		UE_LOGF(LogTemp, Log, "skipped: the test time budget is spent\n-------------------------------\n");
		return;
	}
	UE_LOGF(LogTemp, Log, "min: %f secs, avg: %f secs\n-------------------------------\n", MinTime, TotalTime / RunNo);

#if NO_LOGGING
	printf("%s\nmin: %f secs, avg: %f secs\n-------------------------------\n\n", TCHAR_TO_ANSI(TestName), MinTime, TotalTime / RunNo);
#endif
}

#define UE_BENCHMARK(NumRuns, ...) { TRACE_CPUPROFILER_EVENT_SCOPE_STR(TEXT(#__VA_ARGS__)); Benchmark<NumRuns>(TEXT(#__VA_ARGS__), __VA_ARGS__); }

