// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioMixerWasapiRenderStream.h"

DECLARE_DELEGATE(FAudioMixerReadNextBufferDelegate);

namespace Audio
{
	/**
	 * FWasapiDefaultRenderStream
	 * The default channel output stream. This is the first eight channels
	 * which are reserved for the main outputs of the editor/game.
	 */
	class FWasapiDefaultRenderStream : public FAudioMixerWasapiRenderStream
	{
	public:

		virtual ~FWasapiDefaultRenderStream() = default;

		//~ Begin FAudioMixerWasapiRenderStream
		virtual bool TeardownHardware() override;
		virtual void SubmitBuffer(const uint8* Buffer, const SIZE_T InNumFrames) override;
		virtual void DeviceRenderCallback() override;
		//~ End FAudioMixerWasapiRenderStream

		FAudioMixerReadNextBufferDelegate& OnReadNextBuffer() { return ReadNextBufferDelegate; }

	private:

		/** Delegate called each buffer callback to signal the mixer to process the next buffer. */
		FAudioMixerReadNextBufferDelegate ReadNextBufferDelegate;

		/** Pointer to WASAPI render audio buffer filled in each callback by the mixer in SubmitBuffer(). */
		uint8* RenderBufferPtr = nullptr;
	};
}
