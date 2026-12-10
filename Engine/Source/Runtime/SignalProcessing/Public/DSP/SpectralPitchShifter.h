// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "DSP/STFTProcessor.h"

#define UE_API SIGNALPROCESSING_API

namespace Audio
{

enum class EFormantMode : uint8
{
	/** Formants move with the pitch. */
	Off,
	/** Formants stay at their original frequencies: per-frame smoothed spectral envelope correction (vocals). */
	Smoothed,
};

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
		int32 ZeroPadFactor = 4;    // FFTSize = WindowSize * ZeroPadFactor. Higher values reduce pitch-shift ripple.
		int32 OverlapFactor = 4;    // Clamped to at least 4 to limit pitch-shift ripple; must be <= WindowSize.
	};

	UE_API FSpectralPitchShifter(const FSettings& InSettings);
	UE_API ~FSpectralPitchShifter();

	UE_API void Reset();

	/** Set the pitch shift in semitones (0 = no shift). Clamped to +/-48 semitones (+/-4 octaves). */
	UE_API void SetPitchShift(float InSemitones);

	/** Set the time stretch speed factor (1.0 = original speed, 2.0 = double speed).
	 *  Clamped to [0.01, 100] — 100x slowdown up to 100x speedup. */
	UE_API void SetSpeed(float InSpeedFactor);

	/** Off by default; Off output is identical to a shifter that never set it. Takes effect from the next STFT frame. */
	UE_API void SetFormantMode(EFormantMode InFormantMode);

	/** Fundamental of the source in Hz; sets the envelope smoothing. <= 0 (default): estimated from each frame. */
	UE_API void SetFormantBaseHz(float InFormantBaseHz);

	/** Minimum number of input frames needed to produce the requested number of output
	 *  frames given the current pitch/speed settings and buffered state. The caller
	 *  must provide the requested output capacity and resubmit partially consumed input. */
	UE_API int32 GetInputFramesNeeded(int32 InNumOutputFrames) const;

	struct FProcessResult
	{
		int32 NumInputFramesConsumed = 0;
		int32 NumOutputFramesProduced = 0;
	};

	/** Process whole interleaved frames using bounded, preallocated queues.
	 *  Input and output must not overlap. Output is written before all input is read.
	 *  Input can be partially consumed when output space is exhausted. Retain and
	 *  re-submit the unconsumed suffix; use empty input to drain queued output.
	 *  Returns frame counts (not sample counts) for both buffers. To finish a finite
	 *  stream, feed trailing silence through Process to flush the analysis/OLA tail. */
	[[nodiscard]] UE_API FProcessResult Process(TArrayView<const float> InInterleavedAudio, TArrayView<float> OutInterleavedAudio);

	/** Whether this shifter handles time stretching (speed independent of pitch). */
	bool HandlesTimeStretch() const { return true; }

	/** Processing latency in frames at speed 1. Other speeds have content-dependent onset timing. */
	UE_API int32 GetLatencyFrames() const;

	/** Input frame, counted from Reset, that the next output frame of Process came from. Includes
	 *  latency, carried skips and speed changes; fractional under time stretch; unaffected by pitch.
	 *  Map output to the source timeline with this instead of modelling latency. */
	UE_API double GetOutputSourcePosition() const;

private:
	void ProcessFrame();
	void ComputeFormantEnvelope();
	/** Rough fundamental of the summed energy in FormantEnvelope, in bins: 3-peak estimate, smoothed across frames. */
	float EstimateFundamentalBins();
	/** Energy gain moving the envelope found at InputBin back to OutputBin. */
	float GetFormantGain(float OutputBin, float InputBin) const;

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
	EFormantMode FormantMode = EFormantMode::Off;
	float FormantBaseHz = 0.0f;

	// Spectral envelope of the current frame (channel-summed energy, max then min smoothed), NumBins.
	TArray<float> FormantEnvelope;
	float FormantEnvelopeFloor = 0.0f;
	float FundamentalEstimateWeighted = 0.0f;
	float FundamentalEstimateWeight = 0.0f;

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
	double InputHopAccumulator = 0.0;  // Fractional input position accumulator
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
