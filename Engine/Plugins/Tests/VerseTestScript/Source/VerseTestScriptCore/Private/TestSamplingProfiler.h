// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Trace/Analyzer.h"

// Simple test runner for named test cases with per-case reporting.
//
// -test-profiler-filter= accepts one of:
//   "Benchmark"  - structural tests + benchmark suite checks
//   "Sampling"   - structural tests + SamplingProfiler.versetest checks
//   <exact name> - that single test only
// Structural integrity tests always run regardless of filter.
struct FSamplingProfilerTestRunner
{
    int32 Passed = 0;
    int32 Failed = 0;
    int32 Skipped = 0;
    FString Filter;

    // Run a test case, subject to the filter rules above.
    void Test(const TCHAR* Name, TFunctionRef<bool(FString& OutDetail)> Func);

    // Count a test case that cannot run in this configuration as skipped, logging Reason when the filter selects it.
    void Skip(const TCHAR* Name, const TCHAR* Reason);

    // Whether the filter rules above select a test case.
    bool ShouldRun(const TCHAR* Name) const;

    // Log a summary and return the number of failures.
    int32 Summarize();

    // Opens the .utrace file, runs the analyzer, and checks assertions.
    // Returns the number of test failures.
    static int32 VerifySamplingProfilerTrace(const FString& TraceFilePath);
};

#endif // WITH_VERSE_VM
