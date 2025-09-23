// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Audio.h"
#include "ISubmixBufferListener.h"
#include "IPixelStreaming2AudioProducer.h"

#define UE_API PIXELSTREAMING2_API

namespace UE::PixelStreaming2
{
	class FPatchInputProxy;

	/**
	 * An audio input capable of listening to UE submix's as well as receiving user audio via the PushAudio method.
	 * Any received audio will be passed into the Parent's PushAudio method
	 */
	class FAudioProducer : public ISubmixBufferListener, public IPixelStreaming2AudioProducer
	{
	public:
		static UE_API TSharedPtr<FAudioProducer> Create(Audio::FDeviceId AudioDeviceId, TSharedPtr<FPatchInputProxy> PatchInput);
		static UE_API TSharedPtr<FAudioProducer> Create(TSharedPtr<FPatchInputProxy> PatchInput);
		virtual ~FAudioProducer() = default;

		// For users to manually push non-submix audio into
		UE_API virtual void PushAudio(const float* AudioData, int32 NumSamples, int32 NumChannels, int32 SampleRate) override;

		// ISubmixBufferListener interface
		UE_API virtual void OnNewSubmixBuffer(const USoundSubmix* OwningSubmix, float* AudioData, int32 NumSamples, int32 NumChannels, const int32 SampleRate, double AudioClock) override;

		void ToggleMuted() { bIsMuted = !bIsMuted; }

	protected:
		UE_API FAudioProducer(TSharedPtr<FPatchInputProxy> PatchInput);

	protected:
		TSharedPtr<FPatchInputProxy> PatchInput;
		bool						 bIsMuted = false;
	};
} // namespace UE::PixelStreaming2

#undef UE_API
