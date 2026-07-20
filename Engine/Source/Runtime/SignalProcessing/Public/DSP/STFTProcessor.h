// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "DSP/AlignedBuffer.h"
#include "DSP/AudioFFT.h"
#include "DSP/ModifiedRealFFT.h"
#include "DSP/Dsp.h"

#define UE_API SIGNALPROCESSING_API

namespace Audio
{

/** Reusable STFT (Short-Time Fourier Transform) analysis/synthesis framework.
 *
 *  Handles windowing, zero-padding, FFT/IFFT, and overlap-add. The caller
 *  retrieves the mutable spectrum between analysis and synthesis to perform
 *  spectral modifications (e.g., pitch shifting, filtering).
 *
 *  Supports zero-padding: the analysis window is WindowSize samples, which are
 *  zero-padded to FFTSize (= WindowSize * ZeroPadFactor) before the FFT. This
 *  gives finer spectral resolution without increasing latency. HopSize and
 *  latency are relative to WindowSize, not FFTSize.
 *
 *  Usage:
 *    1. PushAudio() — feed interleaved input
 *    2. while (HasNextFrame()):
 *       a. GetSpectrum(Ch) — get mutable complex spectrum per channel
 *       b. [modify spectrum]
 *       c. SynthesizeFrame() — IFFT + overlap-add + advance
 *    3. PopOutput() — read interleaved output
 */
class FSTFTProcessor
{
public:
	UE_API FSTFTProcessor();
	UE_API ~FSTFTProcessor();

	/** Initialize with separate window and FFT sizes.
	 *  @param InWindowSize   Analysis/synthesis window length in samples (power of 2).
	 *  @param InFFTSize      FFT length in samples (>= InWindowSize, power of 2).
	 *                        Typically InWindowSize * 2 for 2x zero-padding.
	 *  @param InHopSize      Hop size in samples (relative to WindowSize). Must be
	 *                        <= WindowSize/4 so windows overlap at least 4x, which the
	 *                        constant-scalar synthesis normalization requires to be exact.
	 *  @param InNumChannels  Number of interleaved audio channels. */
	UE_API void Initialize(int32 InWindowSize, int32 InFFTSize, int32 InHopSize, int32 InNumChannels);

	UE_API void Reset();

	/** Push interleaved audio into the input buffer. */
	UE_API void PushAudio(TArrayView<const float> InInterleavedAudio);

	/** Whether enough input has been buffered for the next STFT frame. */
	UE_API bool HasNextFrame() const;

	/** Get the complex spectrum for a channel. The returned view is mutable —
	 *  the caller modifies it in-place before calling SynthesizeFrame().
	 *  Layout: interleaved [Re[0], Im[0], Re[1], Im[1], ...], NumBins complex pairs.
	 *  Must call HasNextFrame() == true before calling this.
	 *  First call per frame triggers analysis (deinterleave + window + zero-pad + FFT). */
	UE_API TArrayView<float> GetSpectrum(int32 ChannelIndex);

	/** IFFT the (modified) spectra, apply synthesis window, overlap-add,
	 *  and advance the input buffer.
	 *  @param InInputAdvanceFrames  How many frames to consume from the input buffer.
	 *                               Negative (default) = use HopSize. Any value >= 0 advances
	 *                               by exactly that many frames — 0 is valid and consumes no
	 *                               input, which is meaningful under time stretching. */
	UE_API void SynthesizeFrame(int32 InInputAdvanceFrames = INDEX_NONE);

	/** Pop interleaved output audio. Returns number of frames actually written. */
	UE_API int32 PopOutput(TArrayView<float> OutInterleavedAudio, int32 InMaxFrames);

	/** Number of output frames currently available. */
	UE_API int32 GetNumOutputFramesAvailable() const;

	int32 GetWindowSize() const { return WindowSize; }
	int32 GetFFTSize() const { return FFTSize; }
	int32 GetHopSize() const { return HopSize; }
	int32 GetNumBins() const { return NumBins; }
	int32 GetNumChannels() const { return NumChannels; }
	int32 GetLatencyFrames() const { return WindowSize; }

private:
	void AnalyzeFrame();

	FModifiedRealFFT ModFFT;
	TUniquePtr<FWindow> AnalysisWindow;

	int32 WindowSize = 0;
	int32 FFTSize = 0;
	int32 HopSize = 0;
	int32 NumChannels = 0;
	int32 NumBins = 0;

	struct FChannelState
	{
		FAlignedFloatBuffer FFTBuffer;          // FFTSize (zero-padded input for FFT)
		FAlignedFloatBuffer Spectrum;           // FFTSize (NumBins * 2 interleaved complex)
		FAlignedFloatBuffer SynthesisFrame;     // FFTSize (IFFT output)
		FAlignedFloatBuffer OutputAccumulator;  // WindowSize (overlap-add)
	};
	TArray<FChannelState> Channels;

	TCircularAudioBuffer<float> InputBuffer;
	TCircularAudioBuffer<float> OutputBuffer;

	bool bInitialized = false;
	bool bFrameAnalyzed = false;

	// Normalization factor for synthesis: accounts for window overlap-add gain
	float SynthesisNormalization = 1.0f;
};

} // namespace Audio

#undef UE_API
