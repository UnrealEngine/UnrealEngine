// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		// Begins capture (e.g. starts a bus, registers a listener). Idempotent. Default no-op for sources with no acquisition step.
		virtual void Start() {}

		// Ends capture and releases the tap. Safe to call more than once.
		virtual void Stop() {}

		// Pops all currently-available interleaved samples into OutSamples. Returns the number of samples written.
		// Must return whole interleaved frames
		virtual int32 PopAudio(TArray<float>& OutSamples) = 0;

		// Number of interleaved channels, or 0 if not yet known.
		virtual int32 GetNumChannels() const = 0;

		// Sample rate in Hz, or 0 if not yet known.
		virtual int32 GetSampleRate() const = 0;

		// Goes up each time the samples stop joining up with the ones before (capture stops, restarts or drops samples), before the
		// first PopAudio that returns audio after the break, so a reader can tell a break from a pause. Read it on the PopAudio
		// thread before each PopAudio, and compare only for a change. The default suits a source that never restarts or drops.
		virtual uint32 GetDiscontinuityCount() const { return 0; }
	};
}
