// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioMixerChannel.h"
#include "Containers/ArrayView.h"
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
	// ChannelLayout is the speaker each interleaved channel feeds. If it's empty or doesn't match NumChannels, channels
	// are weighed in the mixer's channel order.
	UE_API float GetLUFS(const Audio::FAlignedFloatBuffer& InputAudio, float SampleRate, int32 NumChannels, TConstArrayView<EAudioMixerChannel::Type> ChannelLayout = {});
}

#undef UE_API