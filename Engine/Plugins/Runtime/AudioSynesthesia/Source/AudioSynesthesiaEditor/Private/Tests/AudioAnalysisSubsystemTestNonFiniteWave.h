// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <limits>

#include "Sound/SoundWaveProcedural.h"
#include "UObject/ObjectMacros.h"

#include "AudioAnalysisSubsystemTestNonFiniteWave.generated.h"

/** Lets Audio.Editor.AudioAnalysisSubsystem render a sound whose output is NaN, which no imported or 16-bit wave can hold. */
UCLASS(Transient, NotBlueprintable, HideDropdown)
class UAudioAnalysisSubsystemTestNonFiniteWave : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	UAudioAnalysisSubsystemTestNonFiniteWave(const FObjectInitializer& ObjectInitializer)
		: Super(ObjectInitializer)
	{
		// Set up as USynthSound sets up its float generator.
		VirtualizationMode = EVirtualizationMode::PlayWhenSilent;
		NumChannels = 1;
		Duration = INDEFINITELY_LOOPING_DURATION;
		bLooping = true;
		SampleRate = 48000;
	}

	virtual Audio::EAudioMixerStreamDataFormat::Type GetGeneratedPCMDataFormat() const override
	{
		return Audio::EAudioMixerStreamDataFormat::Float;
	}

	virtual int32 OnGeneratePCMAudio(TArray<uint8>& OutAudio, int32 NumSamples) override
	{
		OutAudio.SetNumUninitialized(NumSamples * sizeof(float));
		float* Samples = reinterpret_cast<float*>(OutAudio.GetData());
		for (int32 Index = 0; Index < NumSamples; ++Index)
		{
			Samples[Index] = std::numeric_limits<float>::quiet_NaN();
		}
		return NumSamples;
	}
};
