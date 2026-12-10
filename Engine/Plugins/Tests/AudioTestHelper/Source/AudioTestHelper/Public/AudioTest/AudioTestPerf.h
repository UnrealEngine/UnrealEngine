// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"

// A/B performance-regression helpers for audio workloads: time a workload, then grade an updated implementation
// against a baseline. Grading mirrors Niagara's perf baselines: the candidate/baseline ratio is bucketed into
// Good/Poor/Bad (or Unknown when there's no signal) against the CVar thresholds. Only Poor and Bad are regressions,
// so callers fail a test on !Verdict.IsAcceptable().
namespace AudioTest
{
	// Relative-performance grade for one metric or the overall result. Ordered by severity (Good < Poor < Bad); Unknown
	// means the metric had no usable signal (a zero or negative baseline/candidate).
	enum class EAudioPerfResult : uint8
	{
		Good,
		Poor,
		Bad,
		Unknown,
	};

	AUDIOTESTHELPER_API const TCHAR* LexToString(EAudioPerfResult Result);

	// Timing distribution of a benchmarked workload.
	struct FAudioPerfStats
	{
		double SecondsMin = 0.0;
		double SecondsMedian = 0.0;
	};

	// Ratio and grade of a candidate workload against its baseline. IsAcceptable() passes Good and Unknown (only
	// Poor/Bad are regressions), matching how Niagara flags baseline failures.
	struct FAudioPerfVerdict
	{
		double CpuRatio = 0.0;
		EAudioPerfResult CpuResult = EAudioPerfResult::Unknown;

		bool IsAcceptable() const
		{
			return CpuResult == EAudioPerfResult::Good || CpuResult == EAudioPerfResult::Unknown;
		}
	};

	// Runs Workload NumWarmupIterations times to settle caches, then times it NumIterations more times, capturing the
	// per-iteration timing distribution.
	AUDIOTESTHELPER_API FAudioPerfStats RunBenchmark(int32 NumIterations, int32 NumWarmupIterations,
		TFunctionRef<void()> Workload);

	// Grades Candidate against Baseline on the CPU median using the CVar ratio thresholds, returning the ratio and its
	// grade.
	AUDIOTESTHELPER_API FAudioPerfVerdict Compare(const FAudioPerfStats& Baseline, const FAudioPerfStats& Candidate);

	// One-call A/B helper: benchmarks BaselineWorkload and CandidateWorkload with the same iteration counts, then grades
	// the candidate against the baseline. Equivalent to two RunBenchmark calls fed into Compare.
	AUDIOTESTHELPER_API FAudioPerfVerdict RunAndCompare(int32 NumIterations, int32 NumWarmupIterations,
		TFunctionRef<void()> BaselineWorkload, TFunctionRef<void()> CandidateWorkload);

	// One-line breakdown of a verdict for logging.
	AUDIOTESTHELPER_API FString ToReportString(const FAudioPerfVerdict& Verdict);
}