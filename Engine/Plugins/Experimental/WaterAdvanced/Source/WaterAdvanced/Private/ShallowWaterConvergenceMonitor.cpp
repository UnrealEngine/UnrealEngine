// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// The trend is fitted over up to this many windows of history, and the drift it implies over the sampled span is
	// what the tolerance applies to. The test waits until the samples cover at least two windows. Six windows is what
	// it takes for slowly wandering turbulence to stop looking like a trend; shorter histories flap red and green.
	constexpr int32 TrendHistoryWindows = 6;
	constexpr int32 MinTrendSpanWindows = 2;

	// Leaving convergence takes a clearer drift, held for a whole window of samples, than entering it took, so one
	// noisy stretch tilting the fit cannot flip the state.
	constexpr float LeaveToleranceMultiplier = 3.f;

	// Theil-Sen needs a few points to mean anything; above the cap the history is subsampled to bound the pair count.
	constexpr int32 MinTrendSamples = 8;
	constexpr int32 MaxTrendSamples = 60;

	// A slope within this many standard errors of zero is noise, not drift.
	constexpr float SlopeNoiseMultiplier = 2.f;

	// Turbulence is correlated from one sample to the next, which makes a slope look more certain than it is. The
	// correction is capped: beyond this the series is barely informative and the window is the right knob.
	constexpr float MaxLagOneAutocorrelation = 0.9f;

	// Means over the whole river are precise and even a slow fill matters for a bake, so their drift counts this much
	// more than the drift of the residuals, which are noisy by nature.
	constexpr float BulkStateDriftWeight = 5.f;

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

	struct FSeriesTrend
	{
		/** Median value of the series. */
		float Level = 0.f;

		/** Fitted change per second. */
		float Slope = 0.f;

		/** Standard error of the slope, from the spread of the samples around the fit. */
		float SlopeNoise = 0.f;
	};

	/** Robust linear trend of one series: the Theil-Sen slope (median of all pairwise slopes), so a few outliers such as
	 *  an editor hitch stretching one interval cannot tilt it, with the slope's standard error from the residual spread,
	 *  widened for the sample-to-sample correlation of the residuals. */
	template <typename GetValueType>
	FSeriesTrend ComputeSeriesTrend(const TArray<FShallowWaterConvergenceSample>& History, GetValueType GetValue)
	{
		// Times are rebased on the oldest sample: elapsed time grows for as long as the sim runs, and float precision
		// on hour-scale values would otherwise eat into half-second spacings.
		const float TimeOrigin = History[0].Time;
		const int32 Stride = FMath::Max(1, FMath::DivideAndRoundUp(History.Num(), MaxTrendSamples));
		TArray<float, TInlineAllocator<MaxTrendSamples>> Times;
		TArray<float, TInlineAllocator<MaxTrendSamples>> Values;
		for (int32 Index = 0; Index < History.Num(); Index += Stride)
		{
			Times.Add(History[Index].Time - TimeOrigin);
			Values.Add(GetValue(History[Index]));
		}
		const int32 Num = Values.Num();

		FSeriesTrend Trend;
		TArray<float, TInlineAllocator<MaxTrendSamples>> SortedValues(Values);
		Trend.Level = ComputeMedian(SortedValues);

		TArray<float> PairSlopes;
		PairSlopes.Reserve(Num * (Num - 1) / 2);
		for (int32 First = 0; First < Num; ++First)
		{
			for (int32 Second = First + 1; Second < Num; ++Second)
			{
				const float DeltaTime = Times[Second] - Times[First];
				if (DeltaTime > UE_KINDA_SMALL_NUMBER)
				{
					PairSlopes.Add((Values[Second] - Values[First]) / DeltaTime);
				}
			}
		}
		if (PairSlopes.Num() == 0)
		{
			return Trend;
		}
		Trend.Slope = ComputeMedian(PairSlopes);

		TArray<float, TInlineAllocator<MaxTrendSamples>> Intercepts;
		float MeanTime = 0.f;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			Intercepts.Add(Values[Index] - Trend.Slope * Times[Index]);
			MeanTime += Times[Index];
		}
		MeanTime /= static_cast<float>(Num);
		const float Intercept = ComputeMedian(Intercepts);

		TArray<float, TInlineAllocator<MaxTrendSamples>> Residuals;
		TArray<float, TInlineAllocator<MaxTrendSamples>> AbsoluteResiduals;
		float SumSquaredTimeDeviation = 0.f;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const float Residual = Values[Index] - (Intercept + Trend.Slope * Times[Index]);
			Residuals.Add(Residual);
			AbsoluteResiduals.Add(FMath::Abs(Residual));
			SumSquaredTimeDeviation += FMath::Square(Times[Index] - MeanTime);
		}

		// 1.4826 scales a median absolute deviation to the standard deviation of normally distributed noise.
		const float Sigma = 1.4826f * ComputeMedian(AbsoluteResiduals);
		if (SumSquaredTimeDeviation <= UE_KINDA_SMALL_NUMBER)
		{
			return Trend;
		}

		// Positively correlated residuals carry fewer independent observations than their count suggests; the standard
		// error of the slope grows by sqrt((1 + r) / (1 - r)) for lag-one autocorrelation r.
		float LaggedProductSum = 0.f;
		float SquaredSum = 0.f;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			SquaredSum += FMath::Square(Residuals[Index]);
			if (Index > 0)
			{
				LaggedProductSum += Residuals[Index - 1] * Residuals[Index];
			}
		}
		const float Autocorrelation = SquaredSum > UE_KINDA_SMALL_NUMBER ? FMath::Clamp(LaggedProductSum / SquaredSum, 0.f, MaxLagOneAutocorrelation) : 0.f;
		const float CorrelationInflation = FMath::Sqrt((1.f + Autocorrelation) / (1.f - Autocorrelation));

		Trend.SlopeNoise = CorrelationInflation * Sigma / FMath::Sqrt(SumSquaredTimeDeviation);
		return Trend;
	}

	/** Drift over the span beyond what the series' own noise explains, relative to the series level. */
	float ComputeSignificantDrift(const FSeriesTrend& Trend, float SpanSeconds, float NoiseFloor)
	{
		const float SignificantSlope = FMath::Max(0.f, FMath::Abs(Trend.Slope) - SlopeNoiseMultiplier * Trend.SlopeNoise);
		return SignificantSlope * SpanSeconds / FMath::Max(FMath::Abs(Trend.Level), NoiseFloor);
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

	const float WindowSeconds = FMath::Max(Settings.PlateauWindowSeconds, MinTrendSamples * Settings.SampleIntervalSeconds / TrendHistoryWindows);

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
	DriftingSamples = 0;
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

	const float HistoryStart = State.ElapsedSeconds - TrendHistoryWindows * WindowSeconds;
	History.RemoveAll([HistoryStart](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.Time < HistoryStart; });

	// The sample just added can itself be older than the retained span after a stall longer than the history, so the
	// count check has to come before anything indexes the array.
	const bool bEnoughHistory = History.Num() >= MinTrendSamples && History.Last().Time - History[0].Time >= MinTrendSpanWindows * WindowSeconds;

	bool bPlateau = false;
	if (bEnoughHistory)
	{
		// The residuals flat means the texel-level churn is stationary; the bulk state flat means the river is not still
		// filling, spreading or speeding up underneath that churn. Each series is judged by its own trend rather than by
		// comparing adjacent windows: a turbulent cascade, or a near-still channel riding on half-float flicker, swings
		// between windows by far more than any tolerance without drifting anywhere.
		const float SampledSpanSeconds = History.Last().Time - History[0].Time;
		const float VelocityResidualDrift = ComputeSignificantDrift(ComputeSeriesTrend(History, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.VelocityResidual; }), SampledSpanSeconds, MinVelocityResidual);
		const float DepthResidualDrift = ComputeSignificantDrift(ComputeSeriesTrend(History, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.DepthResidual; }), SampledSpanSeconds, MinDepthResidual);
		const float MeanDepthDrift = ComputeSignificantDrift(ComputeSeriesTrend(History, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.MeanDepth; }), SampledSpanSeconds, MinMeanDepth);
		const float MeanSpeedDrift = ComputeSignificantDrift(ComputeSeriesTrend(History, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.MeanSpeed; }), SampledSpanSeconds, MinMeanSpeed);
		const float WetTexelCountDrift = ComputeSignificantDrift(ComputeSeriesTrend(History, [](const FShallowWaterConvergenceSample& HistorySample) { return HistorySample.WetTexelCount; }), SampledSpanSeconds, MinWetTexelCount);

		const float BulkStateDrift = BulkStateDriftWeight * FMath::Max3(MeanDepthDrift, MeanSpeedDrift, WetTexelCountDrift);
		State.Change = FMath::Max3(VelocityResidualDrift, DepthResidualDrift, BulkStateDrift);
		bPlateau = State.Change <= Settings.PlateauTolerance;
	}
	else
	{
		// Without enough history the test cannot be run, so a previous verdict cannot be kept either: this happens after
		// the window is lengthened or a stall outlasts the history.
		PlateauSamples = 0;
		DriftingSamples = 0;
		State.bConverged = false;
	}

	UE_LOGF(LogShallowWater, Verbose, "Shallow water convergence: t=%.1fs velocity residual=%f cm/s^2 depth residual=%f cm/s mean depth=%.1f cm mean speed=%.1f cm/s change=%.1f%% (%u wet texels)", Sample.Time, Sample.VelocityResidual, Sample.DepthResidual, Sample.MeanDepth, Sample.MeanSpeed, 100.f * State.Change, Result.CurrentWetTexelCount);

	PlateauSamples = bPlateau ? PlateauSamples + 1 : 0;

	const int32 LeaveSamples = FMath::Max(Settings.SamplesRequired, FMath::CeilToInt32(WindowSeconds / Settings.SampleIntervalSeconds));
	const bool bDrifting = State.Change > LeaveToleranceMultiplier * Settings.PlateauTolerance;
	DriftingSamples = bDrifting ? DriftingSamples + 1 : 0;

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
	else if (State.bConverged && DriftingSamples >= LeaveSamples)
	{
		State.bConverged = false;
	}
}

#endif // WITH_EDITOR
