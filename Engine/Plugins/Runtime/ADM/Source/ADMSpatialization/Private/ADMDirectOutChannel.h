// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioMixer.h"
#include "Containers/Array.h"
#include "DSP/AlignedBuffer.h"
#include "IAudioExtensionPlugin.h"


namespace UE::ADM::Spatialization
{
	class ADMSPATIALIZATION_API FSourceDirectOut
	{
	public:
		FSourceDirectOut() = delete;
		FSourceDirectOut(const int32 InChannelIndex, const uint32 InNumSamples, Audio::IAudioMixerPlatformInterface* InMixerPlatform);
		~FSourceDirectOut();

		void ProcessDirectOut(const FAudioPluginSourceInputData& InInputData);
		void ProcessSilience();

		void SetIsActive(const bool bInIsActive) { bIsActive = bInIsActive;  }
		bool GetIsActive() const { return bIsActive; }

	private:
		static TUniquePtr<Audio::FAlignedFloatBuffer> SilienceBuffer;

		FCriticalSection DestructorCriticalSection;

		bool bIsActive = false;
		Audio::IAudioMixerPlatformInterface* MixerPlatform = nullptr;
		int32 ChannelIndex = INDEX_NONE;

		void InitializeTempBuffers(const uint32 InNumSamples);
	};

} // namespace UE::ADM::Spatialization
