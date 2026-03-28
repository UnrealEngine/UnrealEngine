// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Sound/SoundGenerator.h"

namespace Audio
{
	class FMixerDevice;
}

class FSoundWaveProxy;
class FSoundWaveProxyPlayer;

namespace UE::Subsonic
{

	// A sound generator that can be used to play back a wave file

	class FWaveGenerator : public ISoundGenerator
	{
	public:
		explicit FWaveGenerator(const TSharedPtr<FSoundWaveProxy>& SoundWaveProxy, Audio::FMixerDevice* MixerDevice);
		virtual ~FWaveGenerator() override;

		virtual int32 OnGenerateAudio(float* OutAudio, int32 InNumSamples) override;
		virtual int32 GetNumChannels() const override;

		virtual bool IsFinished() const override;
	
	protected:
		TUniquePtr<FSoundWaveProxyPlayer> Player;
	};
}