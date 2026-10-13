// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Sound/SoundGenerator.h"

namespace Audio
{
	class FMixerDevice;
}

class FSoundWaveData;
class FSoundWaveProxyPlayer;

namespace UE::Subsonic
{

	// A pure wave-file player. Volume scaling and relay communication are handled
	// by the outer FSubsonicGenerator wrapper.
	class FWaveGenerator : public ISoundGenerator
	{
	public:
		FWaveGenerator(TSharedRef<const FSoundWaveData> SoundWaveData, Audio::FMixerDevice* MixerDevice);

		virtual ~FWaveGenerator() override;

		virtual int32 OnGenerateAudio(float* OutAudio, int32 InNumSamples) override;
		virtual int32 GetNumChannels() const override;
		virtual bool IsFinished() const override;

		// Render thread: the wave's length and the player's position in it, in seconds of source time. The player
		// never loops, so the position only rises.
		float GetDurationSeconds() const;
		float GetPlaybackSeconds() const;

		// Render thread: moves playback Seconds into the wave. A wave without seek support decodes its way there,
		// which costs that much decoding at once.
		void SeekToSeconds(float Seconds);

	protected:
		TUniquePtr<FSoundWaveProxyPlayer> Player;
		bool bIsSeekable = false;
	};
}
