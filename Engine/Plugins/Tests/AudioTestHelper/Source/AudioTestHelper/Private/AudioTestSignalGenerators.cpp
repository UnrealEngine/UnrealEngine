// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioTest/AudioTestSignalGenerators.h"

#include "Math/UnrealMathUtility.h"

namespace AudioTest
{
	void GenerateSineSampleForFrame(Audio::FAlignedFloatBuffer& InOutBuffer, uint16 NumChannels, int64 Frame, float Amplitude, float Frequency, float SampleRate)
	{
		check(SampleRate > 0.f);
		check(Frequency <= SampleRate / 2.f); // Stay at or below the Nyquist frequency to avoid aliasing

		const float TimeInSeconds = static_cast<float>(Frame) / SampleRate;
		const float PhaseInRadians = 2.f * UE_PI * Frequency * TimeInSeconds; // Standard formula for the instantaneous phase of a sine wave
		const float SampleValue = Amplitude * FMath::Sin(PhaseInRadians);

		for (uint16 Channel = 0; Channel < NumChannels; ++Channel)
		{
			InOutBuffer[Frame * NumChannels + Channel] = SampleValue;
		}
	}

	void GenerateSineWave(Audio::FAlignedFloatBuffer& OutBuffer, int64 NumSamples, uint16 NumChannels, float Amplitude, float Frequency, float SampleRate)
	{
		check(SampleRate > 0.f);
		check(Frequency <= SampleRate / 2.f); // Stay at or below the Nyquist frequency to avoid aliasing
		check(NumChannels > 0);
		check(NumSamples % NumChannels == 0);
		check(NumSamples <= INT32_MAX);

		OutBuffer.SetNumUninitialized(NumSamples);

		const int64 NumFrames = NumSamples / NumChannels;

		for (int64 Frame = 0; Frame < NumFrames; ++Frame)
		{
			GenerateSineSampleForFrame(OutBuffer, NumChannels, Frame, Amplitude, Frequency, SampleRate);
		}
	}

	void GenerateTwoAmplitudeSineWave(Audio::FAlignedFloatBuffer& OutBuffer, int64 NumSamples, uint16 NumChannels, float FirstHalfAmplitude, float SecondHalfAmplitude, float Frequency, float SampleRate)
	{
		check(SampleRate > 0.f);
		check(Frequency <= SampleRate / 2.f); // Stay at or below the Nyquist frequency to avoid aliasing
		check(NumChannels > 0);
		check(NumSamples % NumChannels == 0);
		check(NumSamples <= INT32_MAX);

		OutBuffer.SetNumUninitialized(NumSamples);

		const int64 NumFrames = NumSamples / NumChannels;
		const int64 HalfFrame = NumFrames / 2;

		for (int64 Frame = 0; Frame < NumFrames; ++Frame)
		{
			const float Amplitude = Frame < HalfFrame ? FirstHalfAmplitude : SecondHalfAmplitude;

			GenerateSineSampleForFrame(OutBuffer, NumChannels, Frame, Amplitude, Frequency, SampleRate);
		}
	}
}
