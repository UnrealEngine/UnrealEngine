// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Abstraction over a real-time interleaved audio source
	 */
	class IAudioSampleSource
	{
	public:
		virtual ~IAudioSampleSource() = default;

		// Pops all currently-available interleaved samples into OutSamples. Returns the number of samples written.
		// Must return whole interleaved frames
		virtual int32 PopAudio(TArray<float>& OutSamples) = 0;

		// Number of interleaved channels, or 0 if not yet known.
		virtual int32 GetNumChannels() const = 0;

		// Sample rate in Hz, or 0 if not yet known.
		virtual int32 GetSampleRate() const = 0;
	};
}
