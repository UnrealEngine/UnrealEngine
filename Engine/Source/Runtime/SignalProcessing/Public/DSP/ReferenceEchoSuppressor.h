// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "DSP/AlignedBuffer.h"
#include "Templates/UniquePtr.h"

#define UE_API SIGNALPROCESSING_API

namespace Audio
{
	class IFFTAlgorithm;
	class FWindow;
	class FIntegerDelay;
	template <typename InSampleType> class TSlidingBuffer;
}

/**
 * Flat-gain spectral-subtraction echo/bleed suppressor.
 *
 * Removes a known reference signal (e.g. a backing track coming back through a
 * speaker) from a captured mic signal before downstream analysis. It runs its own
 * STFT internally — window -> FFT -> per-bin attenuation -> inverse FFT -> overlap-add —
 * and buffers across calls, so callers may push audio in any block size and get the
 * same result. Mono in / mono out.
 *
 * Each block attenuates the mic bins where the reference has energy:
 *
 *     H(k) = max(|Mic(k)|^2 - Beta * (G*|Ref(k)|)^2, 0) / |Mic(k)|^2   (clamped to a floor)
 *
 * H(k) scales the mic magnitude while the mic phase is kept; the reference only forms
 * the mask and is never mixed into the output. G is a single broadband gain (v1: no
 * per-bin / adaptive gain). Mic and reference must share a sample rate; the reference
 * is time-aligned to the mic internally via ReferenceDelayMs.
 */
class FReferenceEchoSuppressor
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

		// Broadband gain (G) applied to the reference magnitude before subtraction;
		// compensates the speaker->mic path level. 1.0 uses the reference as-is.
		float ReferenceGain = 1.0f;

		// Over-subtraction factor (Beta) on the estimated echo power per bin:
		// 1.0 subtracts the estimate, >1 removes more (stronger cancellation, more
		// risk to the wanted signal), 0 disables suppression.
		float OverSubtractionBeta = 1.5f;

		// Lower bound on per-bin attenuation, in dB (e.g. -18 => at most an 18 dB cut).
		// Trades residual echo for fewer musical-noise artifacts.
		float SpectralFloorDb = -18.0f;

		// Delay (D) applied to the reference so it lines up in time with the echo in
		// the mic. Rounded to whole samples internally.
		float ReferenceDelayMs = 0.0f;
	};

	UE_API explicit FReferenceEchoSuppressor(const FSettings& InSettings);
	UE_API ~FReferenceEchoSuppressor();

	/** Tunables, safe to call between ProcessAudio() calls. */
	UE_API void SetOverSubtractionBeta(float InBeta);
	UE_API void SetSpectralFloorDb(float InFloorDb);
	UE_API void SetReferenceGain(float InGain);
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

private:

	// Suppresses one raw FFTSize analysis window (windowed in place), OLA into output FIFO.
	void ProcessOneBlock(Audio::FAlignedFloatBuffer& InMicBlock, Audio::FAlignedFloatBuffer& InRefBlock);

	// Seeds the warm-up state (ctor + Reset): FFTSize-HopSize leading zeros into both
	// sliding buffers, and HopSize-1 leading zeros into the output FIFO.
	void PrimeWarmupState();

	FSettings Settings;
	int32 FFTSize = 1024;
	int32 HopSize = 256;

	// (10^(FloorDb/20))^2
	float SpectralFloorLinearSq = 0.f;

	TUniquePtr<Audio::IFFTAlgorithm> FFT;
	TUniquePtr<Audio::FWindow> AnalysisWindow;

	// reciprocal of (window-overlap sum * FFT round-trip gain), computed at init
	float OlaNormScale = 1.f;

	// Integer-sample reference delay (D). Integer rather than fractional: a sample is
	// far finer than the block-scale alignment the mask needs, and it avoids the extra
	// copies/interpolation of a fractional delay line.
	TUniquePtr<Audio::FIntegerDelay> ReferenceDelay;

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

	// Per-bin power spectra (length FFTSize/2 + 1), filled via ArrayComplexToPower.
	Audio::FAlignedFloatBuffer MicPower, RefPower;

	Audio::FAlignedFloatBuffer IfftOut;

	// Output overlap-add.

	// length FFTSize
	Audio::FAlignedFloatBuffer OlaBuffer;

	// FIFO of finished samples
	Audio::FAlignedFloatBuffer OutReady;
	int32 OutReadyHead = 0;
};

#undef UE_API
