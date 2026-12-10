// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DSP/AlignedBuffer.h"

namespace AudioTest
{
	// Default signal characteristics used when a caller does not specify its own. 440 Hz at -6 dB is a convenient
	// reference tone: well below the Nyquist limit of any common sample rate and loud enough to exercise gain math
	// without clipping.
	namespace SignalDefaults
	{
		inline constexpr float Frequency = 440.f;
		inline constexpr float Amplitude = 0.5f;
		inline constexpr float SampleRate = 44100.f;
	}

	// Writes a single interleaved sine frame into InOutBuffer, replicating the same sample across every channel of that
	// frame so each channel carries an identical waveform. The buffer must already be sized to hold the frame.
	AUDIOTESTHELPER_API void GenerateSineSampleForFrame(Audio::FAlignedFloatBuffer& InOutBuffer, uint16 NumChannels, int64 Frame,
		float Amplitude = SignalDefaults::Amplitude, float Frequency = SignalDefaults::Frequency, float SampleRate = SignalDefaults::SampleRate);

	// Fills OutBuffer with a constant-amplitude interleaved sine wave, sizing it to NumSamples. NumSamples must be a
	// whole number of frames (a multiple of NumChannels) and Frequency must stay at or below the Nyquist limit.
	AUDIOTESTHELPER_API void GenerateSineWave(Audio::FAlignedFloatBuffer& OutBuffer, int64 NumSamples, uint16 NumChannels,
		float Amplitude = SignalDefaults::Amplitude, float Frequency = SignalDefaults::Frequency, float SampleRate = SignalDefaults::SampleRate);

	// Fills OutBuffer with a sine wave whose first half plays at FirstHalfAmplitude and second half at SecondHalfAmplitude.
	AUDIOTESTHELPER_API void GenerateTwoAmplitudeSineWave(Audio::FAlignedFloatBuffer& OutBuffer, int64 NumSamples, uint16 NumChannels,
		float FirstHalfAmplitude, float SecondHalfAmplitude, float Frequency = SignalDefaults::Frequency, float SampleRate = SignalDefaults::SampleRate);
}
