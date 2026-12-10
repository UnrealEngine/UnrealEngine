// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioMixerChannel.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DSP/EnvelopeFollower.h"
#include "DSP/LKFSAnalyzer.h"
#include "Templates/Function.h"

namespace Audio
{
	/** K-weighted energy and peak statistics for one 100ms block of audio. */
	struct FLoudnessBlock
	{
		/** Channel-weighted, K-weighted mean square (BS.1770 scale, so BS1770::MeanSquareToLufs gives LUFS). */
		double WeightedMeanSquare = 0.0;

		/** Largest peak across all channels, linear full scale. */
		float Peak = 0.f;

		/** True if Peak includes inter-sample peaks (4x oversampled true peak), false if it is the largest sample. */
		bool bIsTruePeak = false;

		/** Number of samples whose magnitude exceeded full scale. */
		int32 NumClippedSamples = 0;

		/** True if the block contained a non-finite sample, so its measurements are not meaningful. */
		bool bHasNonFinite = false;
	};

	/** FLoudnessBlockMeter
	 *
	 * Splits interleaved audio into 100ms loudness blocks for the loudness monitor: K-weighted energy from FLKFSAnalyzer,
	 * plus true peak, clipping and non-finite detection, which FLKFSAnalyzer does not measure. Safe on the audio render thread.
	 */
	class FLoudnessBlockMeter
	{
	public:
		static constexpr float BlockDurationSec = 0.1f;

		/** Channels are weighted for loudness by their speaker (BS.1770: surrounds count more, LFE not at all), in the device's own order. */
		FLoudnessBlockMeter(TArrayView<const EAudioMixerChannel::Type> InChannelTypes, float InSampleRate);

		/** Discard all analyzed audio and the partially accumulated block. */
		void Reset();

		/** Analyze interleaved audio, invoking InOnBlock for every block completed by this buffer. */
		void ProcessAudio(TArrayView<const float> InInterleavedAudio, TFunctionRef<void(const FLoudnessBlock&)> InOnBlock);

		/** True peak oversamples 4x and is about half the meter's cost. When disabled, blocks report the largest sample instead. */
		void SetTruePeakEnabled(bool bInEnabled);

		int32 GetNumChannels() const { return NumChannels; }
		float GetSampleRate() const { return SampleRate; }
		int32 GetNumFramesPerBlock() const { return Analyzer.GetNumFramesPerResult(); }
		int32 GetNumFramesInBlock() const { return NumFramesInBlock; }

	private:
		void ProcessChunk(const float* InFrames, int32 InNumFrames);

		static constexpr int32 MaxChunkFrames = 256;

		int32 NumChannels = 0;
		float SampleRate = 0.f;
		int32 NumFramesInBlock = 0;
		int32 NumTaintedResultsLeft = 0;
		int32 NumResultsSpannedByOneSample = 2;

		FLKFSAnalyzer Analyzer;
		FLKFSAnalyzerResults AnalyzerResults;
		TArray<float> SanitizedScratch;

		FLoudnessBlock CurrentBlock;
		bool bCurrentBlockIsTruePeak = true;
		FTruePeak TruePeak;
		bool bTruePeakEnabled = true;
		int32 TruePeakWarmupFramesLeft = 0;
	};
}
