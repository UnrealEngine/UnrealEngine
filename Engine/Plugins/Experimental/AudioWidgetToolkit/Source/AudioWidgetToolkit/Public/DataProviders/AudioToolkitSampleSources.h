// Copyright Epic Games, Inc. All Rights Reserved.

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
	 * Capture is owner-driven: Start() starts the bus and opens the tap, Stop() closes the tap and stops the bus.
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

	private:
		bool RebuildPatchOutput();

		TWeakObjectPtr<UAudioBus> AudioBusWeak;
		FAudioDeviceHandle AudioDeviceHandle;
		::Audio::FPatchOutputStrongPtr PatchOutput;

		uint32 AudioBusId = 0;
		int32 NumChannels = 0;
		int32 SampleRate = 0;
		bool bStarted = false;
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

	private:
		TWeakObjectPtr<USoundSubmix> SubmixWeak;
		FAudioDeviceHandle AudioDeviceHandle;

		TSharedPtr<ISubmixBufferListener, ESPMode::ThreadSafe> Listener;

		bool bStarted = false;
	};
}

#undef UE_API
