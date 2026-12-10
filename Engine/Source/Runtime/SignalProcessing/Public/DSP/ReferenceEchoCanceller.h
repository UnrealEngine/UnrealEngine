// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "DSP/AlignedBuffer.h"
#include "Templates/UniquePtr.h"

#define UE_API SIGNALPROCESSING_API

class FReferenceDelayEstimator;

namespace Audio
{
	class IFFTAlgorithm;
	class FWindow;
	class FIntegerDelay;
	template <typename InSampleType> class TSlidingBuffer;
}

/**
 * Per-bin complex-Wiener reference echo canceller.
 *
 * Removes a known reference signal (e.g. a backing track coming back through a
 * speaker) from a captured mic signal before downstream analysis. It runs its own
 * STFT internally — window -> FFT -> per-bin complex subtraction -> inverse FFT ->
 * overlap-add — and buffers across calls, so callers may push audio in any block size
 * and get the same result. Mono in / mono out.
 *
 * Each block estimates and subtracts the echo via a per-bin complex Wiener filter:
 *
 *     Ĥ(k) = <Mic · conj(Ref)> / (<|Ref|²> + ε)
 *     Out(k) = Mic(k) − Ĥ(k) · Ref(k)
 *
 * The cross- and reference-power spectra are updated each hop with a one-pole smoother
 * (time constant WienerSmoothingTimeConstantMs). Because the cancellation is subtractive
 * (complex subtraction, not magnitude gating), the mic phase is preserved and any
 * near-end voice that is uncorrelated with the reference is left essentially untouched.
 * An embedded delay estimator optionally measures and locks the reference->mic delay
 * before engaging cancellation.
 */
class FReferenceEchoCanceller
{
public:
	struct FSettings
	{
		// Log2 of the FFT / analysis-window size. 10 => 1024-point FFT.
		int32 Log2FFTSize = 10;

		// Samples between successive analysis blocks. 256 == 75% overlap at a 1024
		// window, where the periodic Hann satisfies the overlap-add (COLA) constraint.
		int32 HopSize = 256;

		// Sample rate of both the mic and the reference, in Hz.
		float SampleRate = 48000.f;

		// Delay (D) applied to the reference so it lines up in time with the echo in
		// the mic. Rounded to whole samples internally. Used as the fixed delay only when
		// bAutoAlignDelay is false; otherwise the estimator measures and sets D.
		float ReferenceDelayMs = 0.0f;

		// When true, the canceller measures the reference->mic delay itself via an embedded
		// estimator: it passes the mic through clean until a confident lock, then aligns the
		// reference and engages cancellation for the rest of the session. When false (the
		// default), cancellation runs immediately at the fixed ReferenceDelayMs.
		bool bAutoAlignDelay = false;

		// Auto-align: upper bound on the delay the estimator searches for, in ms.
		float MaxDelayMs = 500.f;

		// Auto-align: seconds of audio cross-correlated per acquisition attempt.
		float AcquireWindowSeconds = 3.f;

		// Auto-align lock gates: required correlation peak-to-median ratio, and required
		// normalized cross-correlation (bleed strength) at the peak lag.
		float DelayMinPeakToMedian = 6.f;
		float DelayMinAbsNCC = 0.1f;

		// Time constant (ms) of the one-pole smoothing of the cross- and reference-power
		// spectra that form Ĥ. Longer = steadier echo-path estimate, slower to track.
		float WienerSmoothingTimeConstantMs = 200.f;

		// Regularization added to the reference power in the Ĥ denominator so silent-reference
		// bins yield Ĥ -> 0 (identity) instead of blowing up.
		float WienerEpsilon = 1e-6f;

		// When true, Ĥ accumulates the cross/reference power over the whole stream (closed-form
		// least-squares); when false (default), one-pole smoothing.
		bool bBatchEstimation = false;

		// --- Voice-guarded residual echo suppression (RES) ---
		bool  bEnableResidualSuppression = false;   // master gate for the gate+RES stage
		float DetectorTimeConstantMs = 300.f;       // coherence detector window (separate, longer than Wiener)
		float GateFloor = 0.05f;                    // min adaptation fraction (bins always slowly re-track)
		float GateWarmupMs = 600.f;                 // full-adapt (gate=1) duration after cancellation engages
		float LeakageTimeConstantMs = 500.f;        // rho smoothing
		float LeakageLearnCoherence = 0.40f;        // rho learns ONLY where raw detector gamma^2 exceeds this
		float PowerTimeConstantMs = 60.f;           // Pref/Pres smoothing for the gain
		float GainSmoothingTimeConstantMs = 50.f;   // anti-musical-noise smoothing of the gain mask
		float ResVocalLoHz = 200.f, ResVocalHiHz = 3000.f;
		// RES aggressiveness on a single 0..1 axis (expanded into the per-bin gamma/beta curve at
		// construction by CurveFromStrength). 0 = vocal core untouched; 0.5 = Protect (soft-voice-safe
		// default); 1 = Aggressive (core suppressed like the edges; NOT soft-safe).
		float ResidualSuppressionStrength = 0.5f;
	};

	UE_API explicit FReferenceEchoCanceller(const FSettings& InSettings);
	UE_API ~FReferenceEchoCanceller();

	/** Tunables, safe to call between ProcessAudio() calls. */
	UE_API void SetReferenceDelayMs(float InDelayMs);

	/** Input->output delay in samples (FFTSize - 1, independent of hop). */
	int32 GetLatencySamples() const { return FFTSize - 1; }

	/**
	 * Push InNumSamples of mic and reference (mono, same SR), receive the same
	 * count of cleaned mic samples. Steady-state: out[n] = clean(mic[n - latency]).
	 * The reference need not be pre-aligned — ReferenceDelayMs is applied internally.
	 */
	UE_API void ProcessAudio(const float* InMic, const float* InReference, float* OutClean, int32 InNumSamples);

	UE_API void Reset();

	/** Auto-align state (for logging/telemetry). In fixed-delay mode the delay is always "locked". */
	UE_API bool IsDelayLocked() const;
	UE_API float GetLockedDelayMs() const;
	UE_API float GetDelayConfidence() const;

private:

	// Processes/cancels one raw FFTSize analysis window (windowed in place), OLA into output FIFO.
	// When bCancellationActive is false (auto-align still acquiring) the per-bin cancellation is
	// skipped, so the block reconstructs as an identity-delayed copy of the mic.
	void ProcessOneBlock(Audio::FAlignedFloatBuffer& InMicBlock, Audio::FAlignedFloatBuffer& InRefBlock);

	// Voice-guarded residual-echo suppression over the post-cancellation residual in MicSpectrum
	// (in place). Called by ProcessOneBlock when Settings.bEnableResidualSuppression.
	void ApplyResidualSuppression();

	// Seeds the warm-up state (ctor + Reset): FFTSize-HopSize leading zeros into both
	// sliding buffers, and HopSize-1 leading zeros into the output FIFO.
	void PrimeWarmupState();

	FSettings Settings;
	int32 FFTSize = 1024;
	int32 HopSize = 256;

	TUniquePtr<Audio::IFFTAlgorithm> FFT;
	TUniquePtr<Audio::FWindow> AnalysisWindow;

	// reciprocal of (window-overlap sum * FFT round-trip gain), computed at init
	float OlaNormScale = 1.f;

	// Integer-sample reference delay (D). Integer rather than fractional: a sample is
	// far finer than the block-scale alignment the mask needs, and it avoids the extra
	// copies/interpolation of a fractional delay line.
	TUniquePtr<Audio::FIntegerDelay> ReferenceDelay;

	// Embedded one-shot delay estimator (only when Settings.bAutoAlignDelay). Drives
	// SetReferenceDelayMs once it locks; until then bCancellationActive stays false (bypass).
	TUniquePtr<FReferenceDelayEstimator> DelayEstimator;

	// False while auto-align is acquiring (identity passthrough); true once the delay is set
	// (a lock, or fixed-delay mode where it is true from construction).
	bool bCancellationActive = true;

	// delay-aligned reference scratch, sized per ProcessAudio call
	Audio::FAlignedFloatBuffer DelayedRef;

	// Input staging: lockstep hopped sliding windows (window = FFTSize, hop = HopSize)
	// over the mic and the delay-aligned reference. Primed with FFTSize-HopSize leading
	// zeros so the first emitted window matches the legacy pre-zeroed analysis ring,
	// keeping framing and the FFTSize-1 latency identical at any host block size.
	TUniquePtr<Audio::TSlidingBuffer<float>> MicSlidingBuffer;
	TUniquePtr<Audio::TSlidingBuffer<float>> RefSlidingBuffer;

	// Per-block analysis scratch; each holds one raw FFTSize block emitted by the
	// sliding buffer, windowed in place before the forward FFT. (Also FFTSize+2 capable.)
	Audio::FAlignedFloatBuffer MicBlock, RefBlock;
	Audio::FAlignedFloatBuffer MicSpectrum, RefSpectrum;

	// Per-bin smoothed cross-power <Mic·conj(RefDelayed)> (complex, real+imag split) and
	// reference power <|RefDelayed|^2> (real). Ĥ(k) = CrossPower(k) / (RefPowerSmoothed(k) + Epsilon).
	Audio::FAlignedFloatBuffer CrossPowerReal;
	Audio::FAlignedFloatBuffer CrossPowerImag;
	Audio::FAlignedFloatBuffer RefPowerSmoothed;

	// RES state (all sized NumBins; active only when Settings.bEnableResidualSuppression)
	Audio::FAlignedFloatBuffer DetectorCrossReal, DetectorCrossImag, DetectorMicPower, DetectorRefPower; // detector cross/auto PSDs
	Audio::FAlignedFloatBuffer DetectorG2;  // per-bin coherence gamma^2 from the detector (scratch, read by RES)
	Audio::FAlignedFloatBuffer LeakageRho;          // residual-echo / reference power ratio
	Audio::FAlignedFloatBuffer ResidPowerSmoothed;  // smoothed |residual|^2
	Audio::FAlignedFloatBuffer RefPowerForRes;      // smoothed |Ref|^2 (RES-rate, separate from Wiener Srr)
	Audio::FAlignedFloatBuffer GainSmoothed;        // one-pole-smoothed suppression gain G(k)
	Audio::FAlignedFloatBuffer GammaCurve, BetaCurve; // precomputed per-bin gamma(k), beta(k)
	float DetectorAlpha = 0.f, LeakageAlpha = 0.f, ResPowerAlpha = 0.f, GainAlpha = 0.f;
	int32 GateWarmupBlocks = 0;
	int32 BlocksSinceActive = 0;

	// One-pole per-hop smoothing coefficient derived from WienerSmoothingTimeConstantMs.
	float WienerSmoothingAlpha = 0.f;

	Audio::FAlignedFloatBuffer IfftOut;

	// Output overlap-add.

	// length FFTSize
	Audio::FAlignedFloatBuffer OlaBuffer;

	// FIFO of finished samples
	Audio::FAlignedFloatBuffer OutReady;
	int32 OutReadyHead = 0;
};

#undef UE_API
