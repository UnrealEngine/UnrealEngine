// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		// Render thread: the wave's length and the player's position in it, in seconds of source time. Until
		// SetLoopWindow, the position only rises.
		float GetDurationSeconds() const;
		float GetPlaybackSeconds() const;

		// Render thread: loops playback from StartSeconds back at StopSeconds, or at the end when StopSeconds is not past
		// StartSeconds. A start too near the end for the player's shortest loop loops the whole wave instead. False, with a
		// warning, for a wave that cannot seek, which plays once: the player's seek back to the loop's start fails without
		// moving, so its loop would never advance.
		bool SetLoopWindow(float StartSeconds, float StopSeconds);

		// Render thread: moves playback Seconds into the wave. A wave without seek support decodes its way there,
		// which costs that much decoding at once.
		void SeekToSeconds(float Seconds);

	protected:
		TUniquePtr<FSoundWaveProxyPlayer> Player;
		FName WaveName;
		bool bIsSeekable = false;
	};
}
