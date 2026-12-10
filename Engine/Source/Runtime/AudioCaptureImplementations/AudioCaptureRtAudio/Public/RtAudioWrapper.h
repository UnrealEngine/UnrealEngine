// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/PimplPtr.h"

class RtAudio; // Forward declare;

namespace Audio
{
	// FRtAudioInputWrapper wraps RtAudio implementation and provides a way to 
	// capture input audio from an hardware audio device. 
	class UE_DEPRECATED(5.3, "FRtAudioInputWrapper is deprecated, please use FAudioCapture instead.") FRtAudioInputWrapper
	{
	public:
		static constexpr uint32 InvalidDeviceID = INDEX_NONE;

		// Callback function for receiving audio from RtAudio
		using FAudioCallback = int (*)(void *OutputBuffer, void *InputBuffer, unsigned int NumFrames, double StreamTime, uint32 StreamStatus, void *UserData);

		// Parameters used for opening streams
		struct FStreamParameters
		{
			uint32 DeviceID = 0;
			uint32 NumChannels = 0;
		};

		// Parameters describing audio input device.
		struct FDeviceInfo
		{
			float PreferredSampleRate = 0.f;
			uint32 NumChannels = 0;
		};

		AUDIOCAPTURERTAUDIO_API FRtAudioInputWrapper();

		// Returns ID of default input device
		AUDIOCAPTURERTAUDIO_API uint32 GetDefaultInputDevice();

		// Returns info about device.
		AUDIOCAPTURERTAUDIO_API FDeviceInfo GetDeviceInfo(uint32 InDeviceID);

		// Opens an audio stream. Returns true on success, false on error. 
		AUDIOCAPTURERTAUDIO_API bool OpenStream(const FStreamParameters& InStreamParams, float InDesiredSampleRate, uint32* InOutDesiredBufferNumFrames, FAudioCallback Callback, void* InUserData);

		// Returns true if the stream is open.
		AUDIOCAPTURERTAUDIO_API bool IsStreamOpen();

		// Starts an open stream
		AUDIOCAPTURERTAUDIO_API void StartStream();

		// Stops stream, discarding any remaining samples
		AUDIOCAPTURERTAUDIO_API void AbortStream();

		// Stops stream, allowing any remaining samples to be played.
		AUDIOCAPTURERTAUDIO_API void StopStream();

		// Close stream and free associated memory.
		AUDIOCAPTURERTAUDIO_API void CloseStream();
	
	private:

		TPimplPtr<RtAudio> Impl;
	};
}

