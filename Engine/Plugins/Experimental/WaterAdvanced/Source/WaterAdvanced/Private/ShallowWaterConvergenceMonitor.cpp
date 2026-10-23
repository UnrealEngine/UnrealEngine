// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "ShallowWaterConvergenceMonitor.h"

#include "Algo/Sort.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "ShallowWaterCommon.h"
#include "ShallowWaterConvergenceProbe.h"

namespace
{
	// Dry texels have zero depth and velocity, so anything above this is water.
	constexpr float WetDepthThresholdCm = 0.01f;

	// Each window needs a couple of samples for a median, however long the sample interval is set.
	constexpr int32 MinSamplesPerWindow = 2;

	// Below these, differences are half-float flicker rather than motion, even for a pond.
	constexpr float MinVelocityResidual = 0.5f;
	constexpr float MinDepthResidual = 0.05f;
	constexpr float MinMeanDepth = 1.0f;
	constexpr float MinMeanSpeed = 1.0f;
	constexpr float MinWetTexelCount = 1.0f;

	/** Sorts in place. */
	float ComputeMedian(TArrayView<float> Values)
	{
		Algo::Sort(Values);
		const int32 Num = Values.Num();
		return (Num % 2 == 1) ? Values[Num / 2] : 0.5f * (Values[Num / 2 - 1] + Values[Num / 2]);
	}

	/** |New - Old| relative to the larger of the two. The noise floor keeps still water, where a value sits near
	 *  zero, reading as unchanged instead of as a large ratio of two tiny numbers. */
	float ComputeRelativeChange(float OldValue, float NewValue, float NoiseFloor)
	{
		return FMath::Abs(NewValue - OldValue) / FMath::Max3(OldValue, NewValue, NoiseFloor);
	}

	/** Relative change of one sample series between the older and the newer window, comparing medians so a single
	 *  outlier (an editor hitch stretching one interval) cannot move the result. Both windows must hold a sample. */
	template <typename GetValueType>
	float ComputeWindowChange(const TArray<FShallowWaterConvergenceSample>& History, float NewerWindowStart, float NoiseFloor, GetValueType GetValue)
	{
		TArray<float, TInlineAllocator<32>> OlderValues;
		TArray<float, TInlineAllocator<32>> NewerValues;
		for (const FShallowWaterConvergenceSample& HistorySample : History)
		{
			if (HistorySample.Time >= NewerWindowStart)
			{
				NewerValues.Add(GetValue(HistorySample));
			}
			else
			{
				OlderValues.Add(GetValue(HistorySample));
			}
		}

		return ComputeRelativeChange(ComputeMedian(OlderValues), ComputeMedian(NewerValues), NoiseFloor);
	}
}

FShallowWaterConvergenceMonitor::FShallowWaterConvergenceMonitor()
	: Probe(MakeShared<FShallowWaterConvergenceProbe, ESPMode::ThreadSafe>())
{
}

FShallowWaterConvergenceMonitor::~FShallowWaterConvergenceMonitor() = default;

void FShallowWaterConvergenceMonitor::Update(FTextureRenderTargetResource* SimGridResource, float DeltaSeconds, const FShallowWaterConvergenceSettings& Settings)
{
	bJustConverged = false;
	State.ElapsedSeconds += DeltaSeconds;

	Probe->Update(SimGridResource, DeltaSeconds, Settings.SampleIntervalSeconds, WetDepthThresholdCm);

	const float WindowSeconds = FMath::Max(Settings.PlateauWindowSeconds, (MinSamplesPerWindow + 1) * Settings.SampleIntervalSeconds);

	FShallowWaterConvergenceResult Result;
	while (Probe->PopResult(Result))
	{
		ProcessResult(Result, WindowSeconds, Settings);
	}
}

void FShallowWaterConvergenceMonitor::Reset()
{
	Probe->Reset();
	History.Reset();
	State = FShallowWaterConvergenceState();
	PlateauSamples = 0;
	bJustConverged = false;
	bConvergedReported = false;
	bWarnedNonFinite = false;
}

void FShallowWaterConvergenceMonitor::ProcessResult(const FShallowWaterConvergenceResult& Result, float WindowSeconds, const FShallowWaterConvergenceSettings& Settings)
{
	if (Result.NonFiniteTexelCount > 0 && !bWarnedNonFinite)
	{
		bWarnedNonFinite = true;
		UE_LOGF(LogShallowWater, Warning, "Shallow water convergence: sim grid contains %u non-finite texels, excluded from the metric", Result.NonFiniteTexelCount);
	}

	if (Result.WetTexelCount == 0 || Result.CurrentWetTexelCount == 0 || Result.IntervalSeconds <= 0.f)
	{
		History.Reset();
		PlateauSamples = 0;
		State.VelocityResidual = 0.f;
		State.DepthResidual = 0.f;
		State.Change = 0.f;
		State.bConverged = false;
		return;
	}

	// Deltas were summed over texels wet in either snapshot; depth and speed describe the current one.
	const double UnionWetTexelCount = static_cast<double>(Result.WetTexelCount);
	const double CurrentWetTexelCount = static_cast<double>(Result.CurrentWetTexelCount);
	FShallowWaterConvergenceSample Sample;
	Sample.Time = Result.SampleTimeSeconds;
	Sample.VelocityResidual = static_cast<float>(Result.SumDeltaSpeed / UnionWetTexelCount / Result.IntervalSeconds);
	Sample.DepthResidual = static_cast<float>(Result.SumDeltaDepth / UnionWetTexelCount / Result.IntervalSeconds);
	Sample.MeanDepth = static_cast<float>(Result.SumDepth / CurrentWetTexelCount);
	Sample.MeanSpeed = static_cast<float>(Result.SumSpeed / CurrentWetTexelCount);
	Sample.WetTexelCount = static_cast<float>(CurrentWetTexelCount);

	State.VelocityResidual = Sample.VelocityResidual;
	State.DepthResidual = Sample.DepthResidual;

	History.Add(Sample);

	const float NewerWindowStart = State.ElapsedSeconds - WindowSeconds;
	const float OlderWindowStart = NewerWindowStart - WindowSeconds;
	History.RemoveAll([OlderWindowStart](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.Time < OlderWindowStart; });

	int32 NumOlderSamples = 0;
	for (const FShallowWaterConvergenceSample& HistorySample : History)
	{
		if (HistorySample.Time < NewerWindowStart)
		{
			++NumOlderSamples;
		}
	}
	const int32 NumNewerSamples = History.Num() - NumOlderSamples;

	bool bPlateau = false;
	if (NumOlderSamples >= MinSamplesPerWindow && NumNewerSamples >= MinSamplesPerWindow)
	{
		// The residuals plateauing means the texel-level churn is stationary; the bulk state plateauing means the
		// river is not still filling, spreading or speeding up at a steady rate underneath that churn.
		const float VelocityResidualChange = ComputeWindowChange(History, NewerWindowStart, MinVelocityResidual, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.VelocityResidual; });
		const float DepthResidualChange = ComputeWindowChange(History, NewerWindowStart, MinDepthResidual, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.DepthResidual; });
		const float MeanDepthChange = ComputeWindowChange(History, NewerWindowStart, MinMeanDepth, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.MeanDepth; });
		const float MeanSpeedChange = ComputeWindowChange(History, NewerWindowStart, MinMeanSpeed, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.MeanSpeed; });
		const float WetTexelCountChange = ComputeWindowChange(History, NewerWindowStart, MinWetTexelCount, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.WetTexelCount; });

		State.Change = FMath::Max(FMath::Max3(VelocityResidualChange, DepthResidualChange, MeanDepthChange), FMath::Max(MeanSpeedChange, WetTexelCountChange));
		bPlateau = State.Change <= Settings.PlateauTolerance;
	}
	else
	{
		// Without two populated windows the test cannot be run, so a previous verdict cannot be kept either: this
		// happens after the window is lengthened or after a stall empties the newer window.
		PlateauSamples = 0;
		State.bConverged = false;
	}

	UE_LOGF(LogShallowWater, Verbose, "Shallow water convergence: t=%.1fs velocity residual=%f cm/s^2 depth residual=%f cm/s mean depth=%.1f cm mean speed=%.1f cm/s change=%.1f%% (%u wet texels)", Sample.Time, Sample.VelocityResidual, Sample.DepthResidual, Sample.MeanDepth, Sample.MeanSpeed, 100.f * State.Change, Result.CurrentWetTexelCount);

	PlateauSamples = bPlateau ? PlateauSamples + 1 : 0;

	if (!State.bConverged && PlateauSamples >= Settings.SamplesRequired)
	{
		State.bConverged = true;
		UE_LOGF(LogShallowWater, Display, "Shallow water river has converged after %.1fs (velocity residual %f cm/s^2, depth residual %f cm/s).", State.ElapsedSeconds, State.VelocityResidual, State.DepthResidual);

		if (!bConvergedReported)
		{
			bConvergedReported = true;
			bJustConverged = true;
		}
	}
	else if (State.bConverged && State.Change > 2.f * Settings.PlateauTolerance)
	{
		// Hysteresis so a change hovering at the tolerance doesn't flip the state every few samples.
		State.bConverged = false;
	}
}

#endif // WITH_EDITOR
