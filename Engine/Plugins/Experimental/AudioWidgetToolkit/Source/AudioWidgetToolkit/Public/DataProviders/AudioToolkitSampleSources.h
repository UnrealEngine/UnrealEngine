// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDeviceHandle.h"
#include "DSP/MultithreadedPatching.h"
#include "Interfaces/IAudioSampleSource.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

class ISubmixBufferListener;
class UAudioBus;
class USoundSubmix;
class UWorld;

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Sample source that taps an audio bus via a patch output.
	 * Capture is owner-driven: Start() opens the tap and starts the bus if it is not running,
	 * Stop() closes the tap and stops the bus only if Start() started it.
	 */
	class FAudioToolkitBusSampleSource : public IAudioSampleSource
	{
	public:
		UE_API FAudioToolkitBusSampleSource(UWorld* const InWorld, UAudioBus* const InAudioBus);

		UE_API virtual ~FAudioToolkitBusSampleSource() override;

		UE_API virtual void Start() override;
		UE_API virtual void Stop() override;

		// Call from game thread
		UE_API virtual int32 PopAudio(TArray<float>& OutSamples) override;

		virtual int32 GetNumChannels() const override { return NumChannels; }
		virtual int32 GetSampleRate() const override { return SampleRate; }
		virtual uint32 GetDiscontinuityCount() const override { return DiscontinuityCount; }

	private:
		bool RebuildPatchOutput();

		// Counts a break in the samples if the current capture returned any, so readers reset before the samples after it.
		void MarkDiscontinuity();

		TWeakObjectPtr<UAudioBus> AudioBusWeak;
		FAudioDeviceHandle AudioDeviceHandle;
		::Audio::FPatchOutputStrongPtr PatchOutput;

		// When the current patch was added; it reads as stale until the audio thread connects it.
		double PatchAddedSeconds = 0.0;

		uint32 AudioBusId = 0;
		int32 NumChannels = 0;
		int32 SampleRate = 0;
		int32 NumFramesPerMixerBuffer = 0;
		uint32 DiscontinuityCount = 0;
		bool bStarted = false;

		// Whether this source started the bus, so Stop() leaves a bus that something else started running.
		bool bStartedAudioBus = false;

		// Whether the audio thread has connected the current patch.
		bool bPatchConnected = false;

		// Whether the current capture has returned samples; a rebuild counts a discontinuity only then.
		bool bPatchDelivered = false;

		// Whether the current patch's capacity is not a whole number of mixer buffers, so a count that is not whole means a drop.
		bool bCountShowsDrops = false;
	};

	/**
	 * Sample source that taps a submix via a submix buffer listener.
	 * Capture is owner-driven: Start() registers the listener, Stop() unregisters it.
	 */
	class FAudioToolkitSubmixSampleSource : public IAudioSampleSource
	{
	public:
		UE_API FAudioToolkitSubmixSampleSource(UWorld* const InWorld, USoundSubmix* const InSubmix);

		UE_API virtual ~FAudioToolkitSubmixSampleSource() override;

		UE_API virtual void Start() override;
		UE_API virtual void Stop() override;

		// Call from game thread
		UE_API virtual int32 PopAudio(TArray<float>& OutSamples) override;

		UE_API virtual int32 GetNumChannels() const override;
		UE_API virtual int32 GetSampleRate() const override;
		virtual uint32 GetDiscontinuityCount() const override { return DiscontinuityCount; }

	private:
		TWeakObjectPtr<USoundSubmix> SubmixWeak;
		FAudioDeviceHandle AudioDeviceHandle;

		TSharedPtr<ISubmixBufferListener, ESPMode::ThreadSafe> Listener;

		uint32 DiscontinuityCount = 0;

		// The listener's dropped-buffer count at the last pop; a change is a gap in the capture.
		uint32 NumDroppedBuffersSeen = 0;

		bool bStarted = false;
	};
}

#undef UE_API
