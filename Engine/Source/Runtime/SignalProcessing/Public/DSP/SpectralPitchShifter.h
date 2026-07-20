// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/ArrayView.h"
#include "DSP/STFTProcessor.h"

#define UE_API SIGNALPROCESSING_API

namespace Audio
{

/** Hybrid phase-vocoder pitch shifter.
 *
 *  Uses FSTFTProcessor for STFT mechanics and refines the output phase in two passes:
 *    Pass 1: horizontal (time) prediction fills every output bin, per channel.
 *    Pass 2: vertical (frequency) refinement, locking each bin to the highest-energy
 *            channel (the "leader") so multichannel phase stays coherent.
 *
 *  Push-based: set pitch/speed via the setters, then call Process() with input/output
 *  buffers. Time stretching is supported via a fractional input hop.
 */
class FSpectralPitchShifter
{
public:
	struct FSettings
	{
		float SampleRate = 48000.0f;
		int32 NumChannels = 2;
		int32 WindowSize = 2048;    // Analysis/synthesis window in samples (power of 2). Determines latency.
		int32 ZeroPadFactor = 4;    // FFTSize = WindowSize * ZeroPadFactor. 4x eliminates amplitude pulsing artifacts.
		int32 OverlapFactor = 4;    // Minimum 4 (constant synthesis normalization needs >= 4x overlap); 8 = higher quality
	};

	UE_API FSpectralPitchShifter(const FSettings& InSettings);
	UE_API ~FSpectralPitchShifter();

	UE_API void Reset();

	/** Set the pitch shift in semitones (0 = no shift). Clamped to +/-48 semitones (+/-4 octaves). */
	UE_API void SetPitchShift(float InSemitones);

	/** Set the time stretch speed factor (1.0 = original speed, 2.0 = double speed).
	 *  Clamped to [0.01, 100] — 100x slowdown up to 100x speedup. */
	UE_API void SetSpeed(float InSpeedFactor);

	/** Minimum number of input frames needed to produce the requested number of output
	 *  frames given the current pitch/speed settings. */
	UE_API int32 GetInputFramesNeeded(int32 InNumOutputFrames) const;

	/** Process interleaved input and produce pitch-shifted interleaved output. Handles
	 *  internal FFT-frame buffering; input and output frame counts may differ under time
	 *  stretching. Returns the number of output frames actually written. */
	UE_API int32 Process(TArrayView<const float> InInterleavedAudio, TArrayView<float> OutInterleavedAudio);

	/** Whether this shifter handles time stretching (speed independent of pitch). */
	bool HandlesTimeStretch() const { return true; }

	/** Processing latency in frames. */
	UE_API int32 GetLatencyFrames() const;

private:
	void ProcessFrame();

	FSTFTProcessor STFT;
	FSettings Settings;
	int32 HopSize = 0;
	int32 NumBins = 0;
	int32 LongVerticalStep = 4;

	// Tonality limit: output bins above a frequency threshold shift additively
	// instead of multiplicatively.
	float TonalityLimitFreqNorm = 0.4f;

	// Current parameters
	float PitchShiftSemitones = 0.0f;
	float PitchFactor = 1.0f;
	float SpeedFactor = 1.0f;

	// Per-channel spectral state
	struct FChannelState
	{
		TArray<float> PrevInputSpectrum;     // NumBins * 2 (interleaved complex)
		TArray<float> PrevOutputSpectrum;    // NumBins * 2 (interleaved complex)
		TArray<float> NewOutputSpectrum;     // NumBins * 2 (interleaved complex)
	};
	TArray<FChannelState> ChannelStates;

	// Per-bin, per-channel prediction data computed in Pass 1, consumed in Pass 2
	struct FBinPrediction
	{
		float InputBin = 0.0f;
		float Energy = 0.0f;
		float InputR = 0.0f;
		float InputI = 0.0f;
	};
	TArray<FBinPrediction> BinPredictions;  // NumChannels * NumBins (channel-major: [Ch * NumBins + b])

	// Time stretching state
	float InputHopAccumulator = 0.0f;  // Fractional input position accumulator
	int32 LastInputAdvance = 0;        // Actual input advance from the previous frame (constructor seeds it to HopSize)
	TArray<float> PrevInputRotationsVariable;  // Per-frame computed, NumBins * 2

	// Silence bypass
	int32 SilenceFrameCount = 0;
	static constexpr float NoiseFloorEnergy = 1e-10f;
	static constexpr int32 SilenceFrameThreshold = 8;

	// Precomputed rotation tables (interleaved complex, NumBins * 2 each)
	TArray<float> CentreTimeRotations;
	TArray<float> PrevOutputRotations;

	// Noise floor for time prediction normalization
	static constexpr float PredictionNoiseFloor = 1e-10f;
};

} // namespace Audio

#undef UE_API
