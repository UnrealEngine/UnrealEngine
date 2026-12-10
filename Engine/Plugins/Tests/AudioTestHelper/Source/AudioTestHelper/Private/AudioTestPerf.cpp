// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioTest/AudioTestPerf.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

namespace AudioTest
{
	// candidate/baseline ratio thresholds at or above which CPU is graded Poor or Bad. Generous, because wall-clock
	// timing on a shared machine is noisy. Console variables so CIS can retune per platform.
	static float CpuPoorRatio = 1.25f;
	static FAutoConsoleVariableRef CVarCpuPoorRatio(TEXT("au.PerfTest.CpuRatioPoor"), CpuPoorRatio,
		TEXT("Audio perf A/B: candidate/baseline CPU-median ratio at or above which a result is graded Poor."));

	static float CpuBadRatio = 1.50f;
	static FAutoConsoleVariableRef CVarCpuBadRatio(TEXT("au.PerfTest.CpuRatioBad"), CpuBadRatio,
		TEXT("Audio perf A/B: candidate/baseline CPU-median ratio at or above which a result is graded Bad."));

	// Grades one metric by its candidate/baseline ratio, returning Unknown when either side lacks a positive signal so
	// a near-zero baseline reads as "no signal" rather than a meaningless ratio. Mirrors Niagara's Compare(float, float, float&).
	static EAudioPerfResult GradeRatio(double Candidate, double Baseline, double PoorRatio, double BadRatio, double& OutRatio)
	{
		if (Candidate > 0.0 && Baseline > 0.0)
		{
			OutRatio = Candidate / Baseline;
			if (OutRatio >= BadRatio)
			{
				return EAudioPerfResult::Bad;
			}
			if (OutRatio >= PoorRatio)
			{
				return EAudioPerfResult::Poor;
			}
			return EAudioPerfResult::Good;
		}

		OutRatio = 0.0;
		return EAudioPerfResult::Unknown;
	}

	const TCHAR* LexToString(EAudioPerfResult Result)
	{
		switch (Result)
		{
		case EAudioPerfResult::Good: return TEXT("Good");
		case EAudioPerfResult::Poor: return TEXT("Poor");
		case EAudioPerfResult::Bad:  return TEXT("Bad");
		default:                     return TEXT("Unknown");
		}
	}

	FAudioPerfStats RunBenchmark(int32 NumIterations, int32 NumWarmupIterations, TFunctionRef<void()> Workload)
	{
		check(NumIterations > 0);
		check(NumWarmupIterations >= 0);

		for (int32 Iteration = 0; Iteration < NumWarmupIterations; ++Iteration)
		{
			Workload();
		}

		TArray<double> Timings;
		Timings.Reserve(NumIterations);

		for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			const double StartSeconds = FPlatformTime::Seconds();
			Workload();
			Timings.Add(FPlatformTime::Seconds() - StartSeconds);
		}

		// Sort to take the min and a median that shrugs off the occasional outlier iteration.
		Timings.Sort();
		const int32 Num = Timings.Num();
		check(Num >= 2);

		FAudioPerfStats Stats;
		Stats.SecondsMin = Timings[0];
		Stats.SecondsMedian = (Num % 2 == 0) ? (Timings[(Num / 2) - 1] + Timings[Num / 2]) * 0.5 : Timings[Num / 2];

		return Stats;
	}

	FAudioPerfVerdict Compare(const FAudioPerfStats& Baseline, const FAudioPerfStats& Candidate)
	{
		FAudioPerfVerdict Verdict;

		Verdict.CpuResult = GradeRatio(Candidate.SecondsMedian, Baseline.SecondsMedian,
			CpuPoorRatio, CpuBadRatio, Verdict.CpuRatio);

		return Verdict;
	}

	FAudioPerfVerdict RunAndCompare(int32 NumIterations, int32 NumWarmupIterations,
		TFunctionRef<void()> BaselineWorkload, TFunctionRef<void()> CandidateWorkload)
	{
		const FAudioPerfStats Baseline = RunBenchmark(NumIterations, NumWarmupIterations, BaselineWorkload);
		const FAudioPerfStats Candidate = RunBenchmark(NumIterations, NumWarmupIterations, CandidateWorkload);

		return Compare(Baseline, Candidate);
	}

	FString ToReportString(const FAudioPerfVerdict& Verdict)
	{
		return FString::Printf(TEXT("CPU %s (x%.3f)"), LexToString(Verdict.CpuResult), Verdict.CpuRatio);
	}
}
