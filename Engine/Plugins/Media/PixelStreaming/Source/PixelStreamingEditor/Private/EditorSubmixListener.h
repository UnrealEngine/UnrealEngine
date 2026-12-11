// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDeviceHandle.h"
#include "ISubmixBufferListener.h"
#include "IPixelStreamingAudioInput.h"

namespace UE::EditorPixelStreaming
{
	class FEditorSubmixListener : public ISubmixBufferListener
	{
	private:
		struct FPrivateToken { explicit FPrivateToken() = default; };

	public:
		static TSharedRef<FEditorSubmixListener, ESPMode::ThreadSafe> Create(const FAudioDeviceHandle& DeviceHandle);
		explicit FEditorSubmixListener(FPrivateToken, const FAudioDeviceHandle& AudioDevice);
		virtual ~FEditorSubmixListener();

		// ISubmixBufferListener interface
		void OnNewSubmixBuffer(const USoundSubmix* OwningSubmix, float* AudioData,
			int32 NumSamples, int32 NumChannels,
			const int32 SampleRate, double AudioClock) override;

		void Shutdown();

		virtual const FString& GetListenerName() const override;

	private:
		Audio::FDeviceId AudioDeviceId;
		TSharedPtr<IPixelStreamingAudioInput> AudioInput;
	};
} // namespace UE::EditorPixelStreaming