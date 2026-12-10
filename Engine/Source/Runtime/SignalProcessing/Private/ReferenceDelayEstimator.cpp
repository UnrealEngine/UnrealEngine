// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/ReferenceDelayEstimator.h"

#include "DSP/BlockCorrelator.h"
#include "DSP/Filter.h"

#include "Algo/Sort.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
	// Band edges for delay correlation. The high-pass strips DC/rumble that biases the
	// correlation; the low-pass keeps the band a real mic captures AND anti-aliases the
	// decimation that follows.
	constexpr float DelayBandHighPassHz = 80.f;
	constexpr float DelayBandLowPassHz = 4000.f;

	// Extra decimated-sample headroom on the history buffers beyond one analysis window, so a
	// block's worth of pushes never overruns before the oldest samples are popped.
	constexpr int32 HistoryHeadroomSamples = 4096;
}

FReferenceDelayEstimator::FReferenceDelayEstimator(const FSettings& InSettings)
	: Settings(InSettings)
{
	const int32 Decimation = FMath::Max(1, Settings.DecimationFactor);
	AnalysisSampleRate = FMath::Max(1.f, Settings.SampleRate / Decimation);

	const float MsToSamples = AnalysisSampleRate / 1000.f;
	WindowSamples = FMath::Max(1, FMath::RoundToInt(Settings.AcquireWindowSeconds * AnalysisSampleRate));
	MinLagSamples = FMath::Max(1, FMath::RoundToInt(Settings.MinDelayMs * MsToSamples));
	MaxLagSamples = FMath::Max(MinLagSamples + 1, FMath::RoundToInt(Settings.MaxDelayMs * MsToSamples));
	ReattemptSamples = FMath::Max(1, FMath::RoundToInt(Settings.ReattemptIntervalSeconds * AnalysisSampleRate));
	GiveUpSamples = FMath::Max(WindowSamples, FMath::RoundToInt(Settings.GiveUpSeconds * AnalysisSampleRate));

	// The cross-correlation is cyclic over the correlator block, so size the block past
	// WindowSamples + MaxLagSamples: the zero-padding then keeps lags up to MaxLagSamples
	// free of wrap-around contamination (a linear correlation in that range).
	// We do our own framing into fixed, zero-padded windows, so the correlator must not
	// window or normalize: that would taper/bias the padded region. This yields a plain
	// zero-padded cross-correlation whose peak sits at the true lag; confidence (peak vs.
	// median) and bleed (normalized cross-correlation) are measured separately below.
	Audio::FBlockCorrelatorSettings CorrelatorSettings;
	CorrelatorSettings.Log2NumValuesInBlock = FMath::Max(1, static_cast<int32>(FMath::CeilLogTwo(WindowSamples + MaxLagSamples)));
	CorrelatorSettings.WindowType = Audio::EWindowType::None;
	CorrelatorSettings.bDoNormalize = false;
	Correlator = MakeUnique<Audio::FBlockCorrelator>(CorrelatorSettings);
	CorrelatorBlockSamples = Correlator->GetNumInputValues();

	auto InitFilter = [this](TUniquePtr<Audio::FBiquadFilter>& Filter, Audio::EBiquadFilter::Type Type, float Cutoff)
	{
		Filter = MakeUnique<Audio::FBiquadFilter>();
		Filter->Init(Settings.SampleRate, /*NumChannels*/ 1, Type, Cutoff);
	};
	InitFilter(MicHighPass, Audio::EBiquadFilter::ButterworthHighPass, DelayBandHighPassHz);
	InitFilter(MicLowPass, Audio::EBiquadFilter::ButterworthLowPass, DelayBandLowPassHz);
	InitFilter(RefHighPass, Audio::EBiquadFilter::ButterworthHighPass, DelayBandHighPassHz);
	InitFilter(RefLowPass, Audio::EBiquadFilter::ButterworthLowPass, DelayBandLowPassHz);

	// History holds at most one window plus a block of push headroom.
	HistoryCapacity = WindowSamples + HistoryHeadroomSamples;
	MicHistory.SetCapacity(HistoryCapacity);
	RefHistory.SetCapacity(HistoryCapacity);

	MicWindow.SetNumZeroed(CorrelatorBlockSamples);
	RefWindow.SetNumZeroed(CorrelatorBlockSamples);
	CorrelationOut.SetNumZeroed(Correlator->GetNumOutputValues());
}

FReferenceDelayEstimator::~FReferenceDelayEstimator() = default;

void FReferenceDelayEstimator::Reset()
{
	MicHighPass->Reset();
	MicLowPass->Reset();
	RefHighPass->Reset();
	RefLowPass->Reset();

	// Re-size to clear contents while keeping the backing allocation. Not Empty(): that frees
	// the internal buffer while Push() still indexes it by Capacity, so the next push would
	// write out of bounds.
	MicHistory.SetCapacity(HistoryCapacity);
	RefHistory.SetCapacity(HistoryCapacity);

	InputSampleCounter = 0;
	DecimatedSinceLastAttempt = 0;
	TotalDecimatedProcessed = 0;
	bGaveUp = false;

	State = EState::Acquiring;
	LockedDelayMs = 0.f;
	LastConfidence = 0.f;
}

void FReferenceDelayEstimator::ProcessBlock(const float* InMic, const float* InReference, int32 InNumSamples)
{
	if (State == EState::Locked || bGaveUp || InNumSamples <= 0)
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceDelayEstimator::ProcessBlock);

	// Band-limit both streams (HPF then LPF). The LPF is also the decimation anti-alias.
	MicFiltered.SetNumUninitialized(InNumSamples);
	RefFiltered.SetNumUninitialized(InNumSamples);
	MicHighPass->ProcessAudio(InMic, InNumSamples, MicFiltered.GetData());
	MicLowPass->ProcessAudio(MicFiltered.GetData(), InNumSamples, MicFiltered.GetData());
	RefHighPass->ProcessAudio(InReference, InNumSamples, RefFiltered.GetData());
	RefLowPass->ProcessAudio(RefFiltered.GetData(), InNumSamples, RefFiltered.GetData());

	// Stride-decimate, keeping the decimation phase continuous across blocks. Start at the first
	// index whose absolute sample position is a multiple of Decimation, then step by Decimation.
	const int32 Decimation = FMath::Max(1, Settings.DecimationFactor);
	MicDecimated.Reset(InNumSamples / Decimation + 1);
	RefDecimated.Reset(InNumSamples / Decimation + 1);
	const int32 FirstKept = static_cast<int32>((Decimation - InputSampleCounter % Decimation) % Decimation);
	for (int32 i = FirstKept; i < InNumSamples; i += Decimation)
	{
		MicDecimated.Add(MicFiltered[i]);
		RefDecimated.Add(RefFiltered[i]);
	}
	InputSampleCounter += InNumSamples;

	const int32 NumDecimated = MicDecimated.Num();
	if (NumDecimated == 0)
	{
		return;
	}

	// Keep only the latest WindowSamples in history. A single large block can decimate to more
	// than the window holds, so keep at most its last WindowSamples and evict enough of the old
	// to fit; this bounds the push to WindowSamples regardless of host block size.
	const int32 NumToKeep = FMath::Min(NumDecimated, WindowSamples);
	const int32 SrcOffset = NumDecimated - NumToKeep;
	const int32 Overflow = (static_cast<int32>(MicHistory.Num()) + NumToKeep) - WindowSamples;
	if (Overflow > 0)
	{
		MicHistory.Pop(Overflow);
		RefHistory.Pop(Overflow);
	}
	MicHistory.Push(MicDecimated.GetData() + SrcOffset, NumToKeep);
	RefHistory.Push(RefDecimated.GetData() + SrcOffset, NumToKeep);

	DecimatedSinceLastAttempt += NumDecimated;
	TotalDecimatedProcessed += NumDecimated;

	// Attempt a lock once a full window has accumulated, throttled to ReattemptSamples.
	if (static_cast<int32>(MicHistory.Num()) >= WindowSamples && DecimatedSinceLastAttempt >= ReattemptSamples)
	{
		DecimatedSinceLastAttempt = 0;
		AttemptAcquire();
	}

	if (State == EState::Acquiring && TotalDecimatedProcessed >= GiveUpSamples)
	{
		bGaveUp = true;
	}
}

void FReferenceDelayEstimator::AttemptAcquire()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceDelayEstimator::AttemptAcquire);

	// Copy the latest window into zero-padded correlator inputs.
	FMemory::Memzero(MicWindow.GetData(), MicWindow.Num() * sizeof(float));
	FMemory::Memzero(RefWindow.GetData(), RefWindow.Num() * sizeof(float));
	MicHistory.Peek(MicWindow.GetData(), WindowSamples);
	RefHistory.Peek(RefWindow.GetData(), WindowSamples);

	// FBlockCorrelate computes Output[k] = Sum_n InputA[n + k] * InputB[n] (the FFT
	// A * conj(B) convention; note this is the opposite lag sign from the header's doc
	// comment). With InputA = mic and InputB = reference and a mic that lags the reference
	// (mic[n] ~ ref[n - D]), the peak therefore sits at the positive lag k = D, where
	// Output[k] is lag k for 0 <= k <= NumInputValues.
	Correlator->CrossCorrelate(MicWindow, RefWindow, CorrelationOut);

	// Find the peak over the admissible lag range [MinLag, MaxLag].
	int32 PeakLag = MinLagSamples;
	float PeakValue = -FLT_MAX;
	for (int32 k = MinLagSamples; k <= MaxLagSamples; ++k)
	{
		const float V = CorrelationOut[k];
		if (V > PeakValue)
		{
			PeakValue = V;
			PeakLag = k;
		}
	}

	if (PeakValue <= 0.f)
	{
		return;   // No positive correlation in range — nothing to lock onto.
	}

	// Confidence = peak / median(|correlation|) across the searched lags. A real bleed peak
	// stands far above the correlation floor; broadband noise leaves the ratio near 1.
	const int32 NumLags = MaxLagSamples - MinLagSamples + 1;
	TArray<float, TInlineAllocator<256>> AbsLags;
	AbsLags.SetNumUninitialized(NumLags);
	for (int32 k = 0; k < NumLags; ++k)
	{
		AbsLags[k] = FMath::Abs(CorrelationOut[MinLagSamples + k]);
	}
	Algo::Sort(AbsLags);
	const float Median = FMath::Max(SMALL_NUMBER, AbsLags[NumLags / 2]);
	const float Confidence = PeakValue / Median;
	LastConfidence = Confidence;

	// Normalized cross-correlation (bleed strength) at the peak lag, computed directly on the
	// decimated window so it is a clean [-1, 1] independent of the correlator's windowing.
	double DotProduct = 0.0;
	double RefEnergy = 0.0;
	double MicEnergy = 0.0;
	const int32 OverlapCount = WindowSamples - PeakLag;
	for (int32 n = 0; n < OverlapCount; ++n)
	{
		const float R = RefWindow[n];
		const float M = MicWindow[n + PeakLag];
		DotProduct += static_cast<double>(R) * M;
		RefEnergy += static_cast<double>(R) * R;
		MicEnergy += static_cast<double>(M) * M;
	}
	const double Denominator = FMath::Sqrt(FMath::Max(UE_DOUBLE_SMALL_NUMBER, RefEnergy * MicEnergy));
	const float NormalizedCorrelation = static_cast<float>(DotProduct / Denominator);

	if (Confidence >= Settings.MinPeakToMedian && FMath::Abs(NormalizedCorrelation) >= Settings.MinAbsNCC)
	{
		LockedDelayMs = 1000.f * static_cast<float>(PeakLag) / AnalysisSampleRate;
		State = EState::Locked;
	}
}
