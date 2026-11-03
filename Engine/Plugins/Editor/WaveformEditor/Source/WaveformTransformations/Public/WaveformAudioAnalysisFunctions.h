// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DSP/AlignedBuffer.h"

#define UE_API WAVEFORMTRANSFORMATIONS_API

namespace WaveformAudioAnalysis
{
	// Highest RMS envelope value as a linear amplitude (not dB, unlike the functions below).
	// Returns 0 if the RMS stays below -70 dBFS or the analysis fails.
	UE_API float GetRMSPeak(const Audio::FAlignedFloatBuffer& InputAudio, float SampleRate, int32 NumChannels);

	UE_API float GetLoudnessPeak(const Audio::FAlignedFloatBuffer& InputAudio, float SampleRate, int32 NumChannels);

	UE_API float GetPeakSampleValue(const Audio::FAlignedFloatBuffer& InputAudio);

	// Gated Loudness K-Weighted relative to Full Scale (Not-Real-Time)
	UE_API float GetLUFS(const Audio::FAlignedFloatBuffer& InputAudio, float SampleRate, int32 NumChannels);
}

#undef UE_API