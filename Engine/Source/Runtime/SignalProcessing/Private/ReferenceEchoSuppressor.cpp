// Copyright Epic Games, Inc. All Rights Reserved.

#include "DSP/ReferenceEchoSuppressor.h"

#include "DSP/AudioFFT.h"
#include "DSP/FFTAlgorithm.h"
#include "DSP/FloatArrayMath.h"
#include "DSP/IntegerDelay.h"
#include "DSP/SlidingWindow.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
	// Reference delay is bounded to one second; far more than the block-scale
	// alignment v1 needs, and matches the prior delay-line capacity.
	int32 RefDelayCapacitySamples(float SampleRate)
	{
		return FMath::Max(1, FMath::CeilToInt(SampleRate));
	}

	int32 RefDelayMsToSamples(float DelayMs, float SampleRate)
	{
		const int32 Samples = FMath::RoundToInt(FMath::Max(0.f, DelayMs) * SampleRate / 1000.f);
		return FMath::Clamp(Samples, 0, RefDelayCapacitySamples(SampleRate));
	}
}

FReferenceEchoSuppressor::FReferenceEchoSuppressor(const FSettings& InSettings)
	: Settings(InSettings)
{
	FFTSize = 1 << InSettings.Log2FFTSize;
	HopSize = FMath::Max(1, InSettings.HopSize);

	Audio::FFFTSettings FftSettings;
	FftSettings.Log2Size = InSettings.Log2FFTSize;
	FftSettings.bArrays128BitAligned = true;
	FftSettings.bEnableHardwareAcceleration = true;
	FFT = Audio::FFFTFactory::NewFFTAlgorithm(FftSettings);
	check(FFT.IsValid());

	// PERIODIC Hann (DFT-even). For analysis-only overlap-add reconstruction the
	// window itself must satisfy the COLA constraint; only the periodic Hann is
	// exactly COLA at hop = N/4 (the symmetric/non-periodic variant leaks at bin 4
	// (~-31 dB), leaving a residual ripple the OLA normalization cannot remove).
	AnalysisWindow = MakeUnique<Audio::FWindow>(Audio::EWindowType::Hann, FFTSize, /*channels*/ 1, /*periodic*/ true);

	ReferenceDelay = MakeUnique<Audio::FIntegerDelay>(
		RefDelayCapacitySamples(InSettings.SampleRate),
		RefDelayMsToSamples(InSettings.ReferenceDelayMs, InSettings.SampleRate));

	const float FloorLin = FMath::Pow(10.f, InSettings.SpectralFloorDb / 20.f);
	SpectralFloorLinearSq = FloorLin * FloorLin;

	const int32 NumBins = FFT->NumOutputFloats() / 2;

	MicSlidingBuffer = MakeUnique<Audio::TSlidingBuffer<float>>(FFTSize, HopSize);
	RefSlidingBuffer = MakeUnique<Audio::TSlidingBuffer<float>>(FFTSize, HopSize);

	MicBlock.SetNumZeroed(FFTSize);
	RefBlock.SetNumZeroed(FFTSize);
	MicSpectrum.SetNumZeroed(FFT->NumOutputFloats());
	RefSpectrum.SetNumZeroed(FFT->NumOutputFloats());
	MicPower.SetNumZeroed(NumBins);
	RefPower.SetNumZeroed(NumBins);
	IfftOut.SetNumZeroed(FFTSize);
	OlaBuffer.SetNumZeroed(FFTSize);
	OutReady.Reserve(FFTSize * 4);

	PrimeWarmupState();

	// --- COLA normalization -------------------------------------------------
	// Reconstruction gain has two independent multiplicative parts:
	//   1) the steady-state sum of the (analysis-only) Hann window across the
	//      overlapping hops, and
	//   2) the FFT forward->inverse round-trip scalar, which differs by platform
	//      FFT convention (some return data * FFTSize, some unity, etc.).
	// We measure (2) empirically with an impulse rather than branching on
	// EFFTScaling, so OlaNormScale is correct regardless of the concrete FFT.
	{
		// (1) Window overlap sum at a steady-state (center) output position.
		Audio::FAlignedFloatBuffer WindowVals;
		WindowVals.Init(1.f, FFTSize);
		AnalysisWindow->ApplyToBuffer(WindowVals.GetData());   // WindowVals = w[n]
		const int32 Center = FFTSize / 2;
		float WindowSum = 0.f;
		for (int32 k = -FFTSize; k <= FFTSize; k += HopSize)
		{
			const int32 Idx = Center + k;
			if (Idx >= 0 && Idx < FFTSize)
			{
				WindowSum += WindowVals[Idx];
			}
		}

		// (2) Empirical FFT round-trip gain: forward+inverse an impulse and read
		// back the scalar at the impulse tap. For a linear real FFT the round-trip
		// is a pure scalar multiply, so Back[0] is exactly that scalar.
		Audio::FAlignedFloatBuffer Probe;
		Probe.SetNumZeroed(FFTSize);
		Audio::FAlignedFloatBuffer ProbeSpec;
		ProbeSpec.SetNumZeroed(FFT->NumOutputFloats());
		Audio::FAlignedFloatBuffer ProbeBack;
		ProbeBack.SetNumZeroed(FFTSize);
		Probe[0] = 1.f;
		FFT->ForwardRealToComplex(Probe.GetData(), ProbeSpec.GetData());
		FFT->InverseComplexToReal(ProbeSpec.GetData(), ProbeBack.GetData());
		const float RoundTrip = (FMath::Abs(ProbeBack[0]) > SMALL_NUMBER) ? ProbeBack[0] : 1.f;

		const float Denom = WindowSum * RoundTrip;
		OlaNormScale = (FMath::Abs(Denom) > SMALL_NUMBER) ? (1.f / Denom) : 1.f;
	}
}

FReferenceEchoSuppressor::~FReferenceEchoSuppressor() = default;

void FReferenceEchoSuppressor::SetOverSubtractionBeta(float InBeta)
{
	Settings.OverSubtractionBeta = FMath::Max(0.f, InBeta);
}

void FReferenceEchoSuppressor::SetSpectralFloorDb(float InFloorDb)
{
	Settings.SpectralFloorDb = InFloorDb;
	const float FloorLin = FMath::Pow(10.f, InFloorDb / 20.f);
	SpectralFloorLinearSq = FloorLin * FloorLin;
}

void FReferenceEchoSuppressor::SetReferenceGain(float InGain)
{
	Settings.ReferenceGain = FMath::Max(0.f, InGain);
}

void FReferenceEchoSuppressor::SetReferenceDelayMs(float InDelayMs)
{
	Settings.ReferenceDelayMs = FMath::Max(0.f, InDelayMs);
	ReferenceDelay->SetDelayLengthSamples(RefDelayMsToSamples(Settings.ReferenceDelayMs, Settings.SampleRate));
}

void FReferenceEchoSuppressor::PrimeWarmupState()
{
	// Input: FFTSize-HopSize leading zeros => the first window each buffer emits is that
	// many zeros followed by the first HopSize input samples — exactly the legacy
	// pre-zeroed analysis ring at its first block. Reproduces the STFT warm-up block alignment
	// (a fresh buffer would otherwise withhold its first window until FFTSize real samples).
	const int32 NumInputPrime = FMath::Max(0, FFTSize - HopSize);
	if (NumInputPrime > 0)
	{
		Audio::FAlignedFloatBuffer ZeroPad;
		ZeroPad.SetNumZeroed(NumInputPrime);
		MicSlidingBuffer->StoreForFutureWindows(ZeroPad);
		RefSlidingBuffer->StoreForFutureWindows(ZeroPad);
	}

	// Output: HopSize-1 leading zeros. The legacy per-sample path interleaved the FIFO
	// drain with block production, so the first HopSize-1 outputs were zero-filled
	// *without* consuming the FIFO — worth HopSize-1 of latency (bringing the total to
	// FFTSize-1) and keeping the read aligned to the global block schedule. Priming that
	// cushion makes the batched drain below underrun-free and bit-identical to that path
	// at any host block size.
	OutReady.Reset();
	OutReady.AddZeroed(FMath::Max(0, HopSize - 1));
	OutReadyHead = 0;
}

void FReferenceEchoSuppressor::Reset()
{
	Audio::ArraySetToConstantInplace(OlaBuffer, 0.f);
	ReferenceDelay->Reset();
	MicSlidingBuffer->Reset();
	RefSlidingBuffer->Reset();
	PrimeWarmupState();
}

void FReferenceEchoSuppressor::ProcessOneBlock(Audio::FAlignedFloatBuffer& InMicBlock, Audio::FAlignedFloatBuffer& InRefBlock)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoSuppressor::ProcessOneBlock);

	// Analysis: window the latest FFTSize samples and transform mic + reference.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoSuppressor::Analyze);

		// InMicBlock/InRefBlock each hold one raw FFTSize block (linear, oldest at [0])
		// just emitted by the sliding buffer; window them in place ahead of the FFT.
		AnalysisWindow->ApplyToBuffer(InMicBlock.GetData());
		AnalysisWindow->ApplyToBuffer(InRefBlock.GetData());

		FFT->ForwardRealToComplex(InMicBlock.GetData(), MicSpectrum.GetData());
		FFT->ForwardRealToComplex(InRefBlock.GetData(), RefSpectrum.GetData());
	}

	// --- Per-bin flat-gain Wiener suppression (operates on MicSpectrum in place) ---
	// H(k) = max(|Mic|^2 - Beta*(G*|Ref|)^2, 0) / |Mic|^2, floored to a spectral
	// floor; applied as a magnitude gain so the mic phase is preserved. Beta=0 or a
	// silent reference leaves the spectrum unchanged (the COLA identity path).
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoSuppressor::Suppress);

		Audio::ArrayComplexToPower(MicSpectrum, MicPower);
		Audio::ArrayComplexToPower(RefSpectrum, RefPower);

		const float Beta = Settings.OverSubtractionBeta;
		const float GSq = Settings.ReferenceGain * Settings.ReferenceGain;
		const int32 NumBins = MicPower.Num();

		// Raw pointers to skip TArray bounds checks in the per-bin hot loop.
		float* RESTRICT MicSpec = MicSpectrum.GetData();
		const float* RESTRICT MicPowerData = MicPower.GetData();
		const float* RESTRICT RefPowerData = RefPower.GetData();

		for (int32 k = 0; k < NumBins; ++k)
		{
			const float MicMagSq = MicPowerData[k];
			const float EchoMagSq = GSq * RefPowerData[k];   // |E|^2 = (G*|Ref|)^2

			float H = FMath::SafeDivide(MicMagSq - Beta * EchoMagSq, MicMagSq);
			H = FMath::Max(H, SpectralFloorLinearSq);
			H = FMath::Clamp(H, 0.f, 1.f);

			const float Gain = FMath::Sqrt(H);
			MicSpec[2 * k]     *= Gain;
			MicSpec[2 * k + 1] *= Gain;
		}
	}

	// Synthesis: inverse transform and overlap-add the block into the output FIFO.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoSuppressor::Synthesize);

		FFT->InverseComplexToReal(MicSpectrum.GetData(), IfftOut.GetData());

		// Overlap-add the block into the output FIFO, emit the leading hop.
		for (int32 i = 0; i < FFTSize; ++i)
		{
			OlaBuffer[i] += IfftOut[i] * OlaNormScale;
		}
		for (int32 i = 0; i < HopSize; ++i)
		{
			OutReady.Add(OlaBuffer[i]);
		}
		// Shift OlaBuffer left by HopSize.
		FMemory::Memmove(OlaBuffer.GetData(), OlaBuffer.GetData() + HopSize, sizeof(float) * (FFTSize - HopSize));
		FMemory::Memset(OlaBuffer.GetData() + (FFTSize - HopSize), 0, sizeof(float) * HopSize);
	}
}

void FReferenceEchoSuppressor::ProcessAudio(const float* InMic, const float* InReference, float* OutClean, int32 InNumSamples)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoSuppressor::ProcessAudio);

	// Delay-align the reference up front (no-op at D=0).
	DelayedRef.SetNumUninitialized(InNumSamples);
	ReferenceDelay->ProcessAudio(MakeArrayView(InReference, InNumSamples), DelayedRef);

	// Hop the mic and delay-aligned reference through their sliding buffers in lockstep.
	// Identical window/hop/priming and identical input length give the two iterators the
	// same window count and offsets, so they advance together; each dereference fills
	// MicBlock / RefBlock with the next raw analysis window. The buffers retain partial
	// windows across calls, so output is identical regardless of host block size.
	Audio::TAutoSlidingWindow<float, Audio::FAudioBufferAlignedAllocator> MicWindows(*MicSlidingBuffer, MakeArrayView(InMic, InNumSamples), MicBlock);
	Audio::TAutoSlidingWindow<float, Audio::FAudioBufferAlignedAllocator> RefWindows(*RefSlidingBuffer, DelayedRef, RefBlock);

	auto RefIt = RefWindows.begin();
	const auto MicEnd = MicWindows.end();
	for (auto MicIt = MicWindows.begin(); MicIt != MicEnd; ++MicIt, ++RefIt)
	{
		// *MicIt / *RefIt refill MicBlock / RefBlock and return them.
		ProcessOneBlock(*MicIt, *RefIt);
	}

	// Drain the cleaned-output FIFO: bulk-copy what's ready, zero-fill any shortfall.
	// Priming keeps the FIFO ahead of the drain, so the shortfall path is only the
	// defensive warm-up case (e.g. a sub-window first call before any block is ready).
	const int32 NumReady = FMath::Min(OutReady.Num() - OutReadyHead, InNumSamples);
	FMemory::Memcpy(OutClean, OutReady.GetData() + OutReadyHead, NumReady * sizeof(float));
	if (NumReady < InNumSamples)
	{
		FMemory::Memzero(OutClean + NumReady, (InNumSamples - NumReady) * sizeof(float));
	}
	OutReadyHead += NumReady;

	// Compact the FIFO occasionally to bound memory.
	if (OutReadyHead > FFTSize * 2)
	{
		OutReady.RemoveAt(0, OutReadyHead, EAllowShrinking::No);
		OutReadyHead = 0;
	}
}
