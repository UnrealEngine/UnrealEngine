// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/ReferenceEchoCanceller.h"

#include "DSP/AudioFFT.h"
#include "DSP/FFTAlgorithm.h"
#include "DSP/FloatArrayMath.h"
#include "DSP/IntegerDelay.h"
#include "DSP/ReferenceDelayEstimator.h"
#include "DSP/SlidingWindow.h"

#include "Math/VectorRegister.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
	// Reference delay is bounded to one second — far more than the block-scale alignment needs.
	int32 RefDelayCapacitySamples(float SampleRate)
	{
		return FMath::Max(1, FMath::CeilToInt(SampleRate));
	}

	int32 RefDelayMsToSamples(float DelayMs, float SampleRate)
	{
		const int32 Samples = FMath::RoundToInt(FMath::Max(0.f, DelayMs) * SampleRate / 1000.f);
		return FMath::Clamp(Samples, 0, RefDelayCapacitySamples(SampleRate));
	}

	// Maps a 0..1 RES "strength" to the over-subtraction (gamma) and gain-floor (beta) endpoints for
	// the vocal CORE and the spectral EDGES. Edges are always suppressed aggressively (no near-end
	// voice there); strength controls how much the vocal CORE is suppressed. Anchored piecewise-linear
	// so strength 0.5 reproduces the "Protect" curve exactly:
	//   s=0   -> core untouched (gamma 0.0, beta 1.0)
	//   s=0.5 -> Protect:    core gamma 0.4, beta 0.70   (the soft-voice-safe default)
	//   s=1.0 -> Aggressive: core gamma 5.0, beta 0.05   (== edges; max depth, not soft-safe)
	struct FResCurveEndpoints { float GammaVocal; float BetaVocal; float GammaEdge; float BetaEdge; };
	FResCurveEndpoints CurveFromStrength(float S)
	{
		S = FMath::Clamp(S, 0.f, 1.f);
		FResCurveEndpoints C;
		C.GammaEdge = 5.0f;
		C.BetaEdge  = 0.05f;
		if (S <= 0.5f)
		{
			const float t = S / 0.5f;                      // [off .. Protect]
			C.GammaVocal = FMath::Lerp(0.0f, 0.4f, t);
			C.BetaVocal  = FMath::Lerp(1.0f, 0.70f, t);
		}
		else
		{
			const float t = (S - 0.5f) / 0.5f;             // [Protect .. Aggressive]
			C.GammaVocal = FMath::Lerp(0.4f, 5.0f, t);
			C.BetaVocal  = FMath::Lerp(0.70f, 0.05f, t);
		}
		return C;
	}
}

FReferenceEchoCanceller::FReferenceEchoCanceller(const FSettings& InSettings)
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

	// Only auto-align mode builds a delay estimator; it owns the delay and keeps cancellation
	// bypassed (bCancellationActive = false) until it locks. Fixed-delay mode has no estimator
	// and is active immediately at the configured ReferenceDelayMs.
	if (InSettings.bAutoAlignDelay)
	{
		FReferenceDelayEstimator::FSettings EstimatorSettings;
		EstimatorSettings.SampleRate = InSettings.SampleRate;
		EstimatorSettings.MaxDelayMs = InSettings.MaxDelayMs;
		EstimatorSettings.AcquireWindowSeconds = InSettings.AcquireWindowSeconds;
		EstimatorSettings.MinPeakToMedian = InSettings.DelayMinPeakToMedian;
		EstimatorSettings.MinAbsNCC = InSettings.DelayMinAbsNCC;
		DelayEstimator = MakeUnique<FReferenceDelayEstimator>(EstimatorSettings);
	}
	bCancellationActive = !InSettings.bAutoAlignDelay;

	const int32 NumBins = FFT->NumOutputFloats() / 2;

	MicSlidingBuffer = MakeUnique<Audio::TSlidingBuffer<float>>(FFTSize, HopSize);
	RefSlidingBuffer = MakeUnique<Audio::TSlidingBuffer<float>>(FFTSize, HopSize);

	MicBlock.SetNumZeroed(FFTSize);
	RefBlock.SetNumZeroed(FFTSize);
	MicSpectrum.SetNumZeroed(FFT->NumOutputFloats());
	RefSpectrum.SetNumZeroed(FFT->NumOutputFloats());

	CrossPowerReal.SetNumZeroed(NumBins);
	CrossPowerImag.SetNumZeroed(NumBins);
	RefPowerSmoothed.SetNumZeroed(NumBins);

	if (InSettings.bEnableResidualSuppression)
	{
		DetectorCrossReal.SetNumZeroed(NumBins);
		DetectorCrossImag.SetNumZeroed(NumBins);
		DetectorMicPower.SetNumZeroed(NumBins);
		DetectorRefPower.SetNumZeroed(NumBins);
		DetectorG2.SetNumZeroed(NumBins);
		LeakageRho.SetNumZeroed(NumBins);
		ResidPowerSmoothed.SetNumZeroed(NumBins);
		RefPowerForRes.SetNumZeroed(NumBins);
		GainSmoothed.Init(1.f, NumBins);

		auto AlphaFromTau = [&](float TauMs){
			const float HopDurSec = (float)HopSize / InSettings.SampleRate;
			return 1.f - FMath::Exp(-HopDurSec / FMath::Max(1e-4f, TauMs / 1000.f));
		};
		DetectorAlpha = AlphaFromTau(InSettings.DetectorTimeConstantMs);
		LeakageAlpha  = AlphaFromTau(InSettings.LeakageTimeConstantMs);
		ResPowerAlpha = AlphaFromTau(InSettings.PowerTimeConstantMs);
		GainAlpha     = AlphaFromTau(InSettings.GainSmoothingTimeConstantMs);
		GateWarmupBlocks = FMath::Max(0, FMath::RoundToInt(InSettings.GateWarmupMs / 1000.f * InSettings.SampleRate / HopSize));

		// Per-bin gamma(k)/beta(k): smooth log-frequency ramp, 0 in the vocal core -> 1 at the edges.
		GammaCurve.SetNumZeroed(NumBins);
		BetaCurve.SetNumZeroed(NumBins);
		const FResCurveEndpoints ResCurve = CurveFromStrength(InSettings.ResidualSuppressionStrength);
		const float BinHz = InSettings.SampleRate / (float)FFTSize;
		for (int32 k = 0; k < NumBins; ++k)
		{
			const float Freq = k * BinHz;
			float Edge = 1.f;
			if (Freq >= InSettings.ResVocalLoHz && Freq <= InSettings.ResVocalHiHz)
			{
				Edge = 0.f;
			}
			else if (Freq >= 150.f && Freq < InSettings.ResVocalLoHz)
			{
				Edge = (FMath::Log2(InSettings.ResVocalLoHz) - FMath::Log2(FMath::Max(1.f, Freq))) / (FMath::Log2(InSettings.ResVocalLoHz) - FMath::Log2(150.f));
			}
			else if (Freq > InSettings.ResVocalHiHz && Freq <= 4000.f)
			{
				Edge = (FMath::Log2(Freq) - FMath::Log2(InSettings.ResVocalHiHz)) / (FMath::Log2(4000.f) - FMath::Log2(InSettings.ResVocalHiHz));
			}
			Edge = FMath::Clamp(Edge, 0.f, 1.f);
			GammaCurve[k] = ResCurve.GammaVocal + (ResCurve.GammaEdge - ResCurve.GammaVocal) * Edge;
			BetaCurve[k]  = ResCurve.BetaVocal  + (ResCurve.BetaEdge  - ResCurve.BetaVocal)  * Edge;
		}
	}

	// a = 1 - exp(-hopDuration / tau): the one-pole step that reaches ~63% of a level
	// change in one time constant, evaluated at the hop rate.
	const float HopDurSec = static_cast<float>(HopSize) / InSettings.SampleRate;
	const float TauSec = FMath::Max(1e-4f, InSettings.WienerSmoothingTimeConstantMs / 1000.f);
	WienerSmoothingAlpha = 1.f - FMath::Exp(-HopDurSec / TauSec);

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

FReferenceEchoCanceller::~FReferenceEchoCanceller() = default;

void FReferenceEchoCanceller::SetReferenceDelayMs(float InDelayMs)
{
	Settings.ReferenceDelayMs = FMath::Max(0.f, InDelayMs);
	ReferenceDelay->SetDelayLengthSamples(RefDelayMsToSamples(Settings.ReferenceDelayMs, Settings.SampleRate));
}

void FReferenceEchoCanceller::PrimeWarmupState()
{
	// Input: FFTSize-HopSize leading zeros so the first window each buffer emits is that many
	// zeros followed by the first HopSize input samples. This sets the STFT warm-up block
	// alignment (a fresh buffer would otherwise withhold its first window until FFTSize real
	// samples have arrived).
	const int32 NumInputPrime = FMath::Max(0, FFTSize - HopSize);
	if (NumInputPrime > 0)
	{
		Audio::FAlignedFloatBuffer ZeroPad;
		ZeroPad.SetNumZeroed(NumInputPrime);
		MicSlidingBuffer->StoreForFutureWindows(ZeroPad);
		RefSlidingBuffer->StoreForFutureWindows(ZeroPad);
	}

	// Output: HopSize-1 leading zeros. These zero-fill the first HopSize-1 outputs without
	// consuming the FIFO, adding HopSize-1 of latency (bringing the total to FFTSize-1) and
	// keeping the read aligned to the global block schedule. Priming that cushion makes the
	// batched drain below underrun-free and bit-identical at any host block size.
	OutReady.Reset();
	OutReady.AddZeroed(FMath::Max(0, HopSize - 1));
	OutReadyHead = 0;
}

void FReferenceEchoCanceller::Reset()
{
	Audio::ArraySetToConstantInplace(OlaBuffer, 0.f);
	Audio::ArraySetToConstantInplace(CrossPowerReal, 0.f);
	Audio::ArraySetToConstantInplace(CrossPowerImag, 0.f);
	Audio::ArraySetToConstantInplace(RefPowerSmoothed, 0.f);
	if (Settings.bEnableResidualSuppression)
	{
		Audio::ArraySetToConstantInplace(DetectorCrossReal, 0.f);
		Audio::ArraySetToConstantInplace(DetectorCrossImag, 0.f);
		Audio::ArraySetToConstantInplace(DetectorMicPower, 0.f);
		Audio::ArraySetToConstantInplace(DetectorRefPower, 0.f);
		Audio::ArraySetToConstantInplace(DetectorG2, 0.f);
		Audio::ArraySetToConstantInplace(LeakageRho, 0.f);
		Audio::ArraySetToConstantInplace(ResidPowerSmoothed, 0.f);
		Audio::ArraySetToConstantInplace(RefPowerForRes, 0.f);
		Audio::ArraySetToConstantInplace(GainSmoothed, 1.f);
	}
	BlocksSinceActive = 0;
	ReferenceDelay->Reset();
	MicSlidingBuffer->Reset();
	RefSlidingBuffer->Reset();
	PrimeWarmupState();

	if (DelayEstimator.IsValid())
	{
		DelayEstimator->Reset();
	}
	bCancellationActive = !Settings.bAutoAlignDelay;
}

bool FReferenceEchoCanceller::IsDelayLocked() const
{
	return DelayEstimator.IsValid() ? DelayEstimator->IsLocked() : true;
}

float FReferenceEchoCanceller::GetLockedDelayMs() const
{
	return DelayEstimator.IsValid() ? DelayEstimator->GetLockedDelayMs() : Settings.ReferenceDelayMs;
}

float FReferenceEchoCanceller::GetDelayConfidence() const
{
	return DelayEstimator.IsValid() ? DelayEstimator->GetConfidence() : 0.f;
}

void FReferenceEchoCanceller::ApplyResidualSuppression()
{
	++BlocksSinceActive;
	TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoCanceller::ProcessOneBlock_RES);
	float* RESTRICT ResSpec = MicSpectrum.GetData();       // now holds the linear residual e(k)
	const float* RESTRICT ResRefSpec = RefSpectrum.GetData();
	float* RESTRICT Pref = RefPowerForRes.GetData();
	float* RESTRICT Pres = ResidPowerSmoothed.GetData();
	float* RESTRICT Rho  = LeakageRho.GetData();
	float* RESTRICT Gsm  = GainSmoothed.GetData();
	const float* RESTRICT G2 = DetectorG2.GetData();
	const float* RESTRICT Gam = GammaCurve.GetData();
	const float* RESTRICT Bet = BetaCurve.GetData();
	const float PowerAlpha = ResPowerAlpha;
	const float RhoAlpha = LeakageAlpha;
	const float GainSmoothAlpha = GainAlpha;
	const float LearnCoh = Settings.LeakageLearnCoherence;

	// Relative epsilon from mean reference power this block (scale-correct).
	const int32 NB = FFT->NumOutputFloats() / 2;
	float MeanRefP = 0.f;
	for (int32 k = 0; k < NB; ++k)
	{
		const float Rr = ResRefSpec[2 * k];
		const float Ri = ResRefSpec[2 * k + 1];
		MeanRefP += Rr * Rr + Ri * Ri;
	}
	const float EpsR = 1e-6f * (MeanRefP / FMath::Max(1, NB)) + 1e-20f;

	for (int32 k = 0; k < NB; ++k)
	{
		const float Er = ResSpec[2 * k];
		const float Ei = ResSpec[2 * k + 1];
		const float Rr = ResRefSpec[2 * k];
		const float Ri = ResRefSpec[2 * k + 1];
		const float ResidP = Er * Er + Ei * Ei;
		const float RefP = Rr * Rr + Ri * Ri;
		Pref[k] += PowerAlpha * (RefP - Pref[k]);
		Pres[k] += PowerAlpha * (ResidP - Pres[k]);

		// Learn rho ONLY on confidently echo-dominated bins; never warm-up-forced.
		if (G2[k] > LearnCoh)
		{
			const float InstRho = ResidP / (Pref[k] + EpsR);
			Rho[k] += RhoAlpha * (InstRho - Rho[k]);
		}

		const float Pecho = Rho[k] * Pref[k];
		const float G = FMath::Max(Bet[k], 1.f - Gam[k] * Pecho / (Pres[k] + EpsR));
		Gsm[k] += GainSmoothAlpha * (G - Gsm[k]);   // temporal smoothing (anti-musical-noise)
		ResSpec[2 * k] = Er * Gsm[k];
		ResSpec[2 * k + 1] = Ei * Gsm[k];
	}
}

void FReferenceEchoCanceller::ProcessOneBlock(Audio::FAlignedFloatBuffer& InMicBlock, Audio::FAlignedFloatBuffer& InRefBlock)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoCanceller::ProcessOneBlock);

	// Analysis: window the latest FFTSize samples and transform mic + reference.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoCanceller::ProcessOneBlock_Analyze);

		// InMicBlock/InRefBlock each hold one raw FFTSize block (linear, oldest at [0])
		// just emitted by the sliding buffer; window them in place ahead of the FFT.
		AnalysisWindow->ApplyToBuffer(InMicBlock.GetData());
		AnalysisWindow->ApplyToBuffer(InRefBlock.GetData());

		FFT->ForwardRealToComplex(InMicBlock.GetData(), MicSpectrum.GetData());
		FFT->ForwardRealToComplex(InRefBlock.GetData(), RefSpectrum.GetData());
	}

	// Cancel the echo, then optionally suppress the residual, in the frequency domain. Skipped
	// while auto-align is still acquiring, so the block reconstructs the mic delayed but unaltered.
	if (bCancellationActive)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoCanceller::ProcessOneBlock_Cancellation);

		const int32 NumBins = FFT->NumOutputFloats() / 2;
		const float Alpha = WienerSmoothingAlpha;
		const float Eps = Settings.WienerEpsilon;
		const bool bBatch = Settings.bBatchEstimation;

		float* RESTRICT MicSpec = MicSpectrum.GetData();
		const float* RESTRICT RefSpec = RefSpectrum.GetData();
		float* RESTRICT Smr_r = CrossPowerReal.GetData();
		float* RESTRICT Smr_i = CrossPowerImag.GetData();
		float* RESTRICT Srr = RefPowerSmoothed.GetData();

		// Hoist detector buffer pointers (only non-null / indexed when bEnableResidualSuppression).
		float* RESTRICT DetectorCrossR  = Settings.bEnableResidualSuppression ? DetectorCrossReal.GetData()  : nullptr;
		float* RESTRICT DetectorCrossI  = Settings.bEnableResidualSuppression ? DetectorCrossImag.GetData()  : nullptr;
		float* RESTRICT DetectorMicP  = Settings.bEnableResidualSuppression ? DetectorMicPower.GetData()   : nullptr;
		float* RESTRICT DetectorRefP  = Settings.bEnableResidualSuppression ? DetectorRefPower.GetData()   : nullptr;
		float* RESTRICT DetectorG2Out  = Settings.bEnableResidualSuppression ? DetectorG2.GetData()    : nullptr;

		for (int32 k = 0; k < NumBins; ++k)
		{
			const float Mr = MicSpec[2 * k];
			const float Mi = MicSpec[2 * k + 1];
			const float Rr = RefSpec[2 * k];
			const float Ri = RefSpec[2 * k + 1];

			// Instantaneous cross-power Mic·conj(Ref) and reference power |Ref|^2.
			const float CrossR = Mr * Rr + Mi * Ri;
			const float CrossI = Mi * Rr - Mr * Ri;
			const float RefP = Rr * Rr + Ri * Ri;

			// Soft coherence gate: scales the Wiener adaptation rate per bin.
			// High coherence (echo-dominated) → Gate≈1 → adapt fully.
			// Low coherence (near-end voice) → Gate≈GateFloor → freeze Ĥ.
			// Warm-up holds Gate=1 so cancellation engages smoothly before the gate activates.
			float Gate = 1.f;
			if (Settings.bEnableResidualSuppression)
			{
				DetectorCrossR[k] += DetectorAlpha * (CrossR - DetectorCrossR[k]);
				DetectorCrossI[k] += DetectorAlpha * (CrossI - DetectorCrossI[k]);
				DetectorMicP[k] += DetectorAlpha * ((Mr * Mr + Mi * Mi) - DetectorMicP[k]);
				DetectorRefP[k] += DetectorAlpha * (RefP - DetectorRefP[k]);
				// Coherence is bounded to [0,1], but the independent PSD smoothers and epsilon floor can
				// push it over; clamp so it can't inflate the gate or the RES rho learn-gate.
				const float G2 = FMath::Min(1.f, (DetectorCrossR[k] * DetectorCrossR[k] + DetectorCrossI[k] * DetectorCrossI[k])
				                 / (DetectorMicP[k] * DetectorRefP[k] + 1e-20f));
				DetectorG2Out[k] = G2;
				Gate = (BlocksSinceActive >= GateWarmupBlocks) ? FMath::Max(G2, Settings.GateFloor) : 1.f;
			}

			if (bBatch)
			{
				Smr_r[k] += CrossR;
				Smr_i[k] += CrossI;
				Srr[k] += RefP;
			}
			else
			{
				const float Ae = Alpha * Gate;     // gate freezes the estimator on near-end voice
				Smr_r[k] += Ae * (CrossR - Smr_r[k]);
				Smr_i[k] += Ae * (CrossI - Smr_i[k]);
				Srr[k]   += Ae * (RefP   - Srr[k]);
			}

			// Ĥ(k) = Smr / (Srr + eps)  (complex numerator, real denominator).
			const float InvDen = 1.f / (Srr[k] + Eps);
			const float Hr = Smr_r[k] * InvDen;
			const float Hi = Smr_i[k] * InvDen;

			// Echo estimate Ĥ·Ref, then complex subtraction in place.
			const float EchoR = Hr * Rr - Hi * Ri;
			const float EchoI = Hr * Ri + Hi * Rr;
			MicSpec[2 * k] = Mr - EchoR;
			MicSpec[2 * k + 1] = Mi - EchoI;
		}

		if (Settings.bEnableResidualSuppression)
		{
			ApplyResidualSuppression();
		}
	}

	// Synthesis: inverse transform and overlap-add the block into the output FIFO.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoCanceller::ProcessOneBlock_Synthesize);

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

void FReferenceEchoCanceller::ProcessAudio(const float* InMic, const float* InReference, float* OutClean, int32 InNumSamples)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FReferenceEchoCanceller::ProcessAudio);

	// Flush denormals to zero for the call: the one-pole smoothers and OLA tail produce
	// sub-normals as signals decay, which silently tank perf on the audio thread without FTZ.
	FScopedFTZFloatMode FTZ;

	// Auto-align: feed the estimator the raw (pre-delay) mic + reference. On the lock
	// transition, align the reference to the measured delay once and engage cancellation for
	// the rest of the session; until then bCancellationActive stays false (identity passthrough).
	if (DelayEstimator.IsValid() && !bCancellationActive)
	{
		DelayEstimator->ProcessBlock(InMic, InReference, InNumSamples);
		if (DelayEstimator->IsLocked())
		{
			SetReferenceDelayMs(DelayEstimator->GetLockedDelayMs());
			bCancellationActive = true;
		}
	}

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
