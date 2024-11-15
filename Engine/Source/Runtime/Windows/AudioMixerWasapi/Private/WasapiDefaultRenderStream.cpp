// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasapiDefaultRenderStream.h"

#include "AudioMixerWasapiLog.h"
#include "WasapiAudioUtils.h"

namespace Audio
{
	bool FWasapiDefaultRenderStream::TeardownHardware()
	{
		ReadNextBufferDelegate.Unbind();

		return FAudioMixerWasapiRenderStream::TeardownHardware();
	}

	void FWasapiDefaultRenderStream::DeviceRenderCallback()
	{
		SCOPED_NAMED_EVENT(FWasapiDefaultRenderStream_DeviceRenderCallback, FColor::Blue);

		if (bIsInitialized)
		{
			uint32 NumFramesPadding = 0;
			AudioClient->GetCurrentPadding(&NumFramesPadding);

			// NumFramesPerDeviceBuffer is the buffer size WASAPI allocated. It is gauranteed to 
			// be at least the amount requested. For example, if we request a 1024 frame buffer, WASAPI
			// might allocate a 1056 frame buffer. The padding is subtracted from the allocated amount
			// to determine how much space is available currently in the buffer.
			const int32 NumFramesAvailable = NumFramesPerDeviceBuffer - NumFramesPadding;
			if (NumFramesAvailable >= static_cast<int32>(RenderStreamParams.NumFrames))
			{
				check(!RenderBufferPtr);

				if (SUCCEEDED(RenderClient->GetBuffer(RenderStreamParams.NumFrames, &RenderBufferPtr)))
				{
					ReadNextBufferDelegate.ExecuteIfBound();

					HRESULT Result = RenderClient->ReleaseBuffer(RenderStreamParams.NumFrames, 0 /* flags */);
					if (FAILED(Result))
					{
						++CallbackBufferErrors;
					}

					RenderBufferPtr = nullptr;
				}
				else
				{
					++CallbackBufferErrors;
				}
			}
		}
	}

	void FWasapiDefaultRenderStream::SubmitBuffer(const uint8* InBuffer, const SIZE_T InNumFrames)
	{
		if (RenderBufferPtr)
		{
			FMemory::Memcpy(RenderBufferPtr, InBuffer, InNumFrames * AudioFormat.GetFrameSizeInBytes());
		}
	}
}
