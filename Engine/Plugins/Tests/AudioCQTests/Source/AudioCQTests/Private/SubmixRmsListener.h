// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDevice.h"
#include "AudioDeviceHandle.h"
#include "DSP/FloatArrayMath.h"
#include "ISubmixBufferListener.h"
#include "Misc/ScopeLock.h"
#include "Sound/SoundSubmix.h"
#include "UObject/WeakObjectPtr.h"

#include <atomic>

namespace AudioCQTests
{
	// Records the RMS of every buffer a submix renders. Tracks the latest and the peak RMS since the last Reset.
	class FSubmixRmsListener : public ISubmixBufferListener
	{
	public:
		FSubmixRmsListener()
			: ListenerName(FString::Printf(TEXT("AudioCQTests.SubmixRmsListener.%d"), NextListenerId.fetch_add(1)))
		{
		}

		virtual void OnNewSubmixBuffer(const USoundSubmix* OwningSubmix, float* AudioData, int32 NumSamples, int32 NumChannels, const int32 SampleRate, double AudioClock) override
		{
			const uint32 BufferGeneration = Generation.load();

			float MeanSquared = 0.0f;
			if (NumSamples > 0)
			{
				Audio::ArrayMeanSquared(TArrayView<const float>(AudioData, NumSamples), MeanSquared);
			}

			const float RMS = FMath::Sqrt(MeanSquared);

			FScopeLock Lock(&StatsCritSec);

			// Drop buffers that started before the last Reset
			if (BufferGeneration != Generation.load())
			{
				return;
			}

			LatestRMS.store(RMS);
			if (RMS > PeakRMS.load())
			{
				PeakRMS.store(RMS);
			}
			BuffersReceived++;
		}

		virtual const FString& GetListenerName() const override
		{
			return ListenerName;
		}

		float GetLatestRMS() const { return LatestRMS.load(); }
		float GetPeakRMS() const { return PeakRMS.load(); }
		int32 GetBuffersReceived() const { return BuffersReceived.load(); }

		void Reset()
		{
			FScopeLock Lock(&StatsCritSec);
			Generation++;
			LatestRMS.store(0.0f);
			PeakRMS.store(0.0f);
			BuffersReceived.store(0);
		}

	private:
		inline static std::atomic<int32> NextListenerId{ 0 };

		const FString ListenerName;
		FCriticalSection StatsCritSec;
		std::atomic<uint32> Generation{ 0 };
		std::atomic<float> LatestRMS{ 0.0f };
		std::atomic<float> PeakRMS{ 0.0f };
		std::atomic<int32> BuffersReceived{ 0 };
	};

	// Registers an FSubmixRmsListener on a submix for the lifetime of this object
	class FScopedSubmixRmsListener
	{
	public:
		FScopedSubmixRmsListener(FAudioDeviceHandle InAudioDevice, USoundSubmix& InSubmix)
			: AudioDevice(MoveTemp(InAudioDevice))
			, Submix(&InSubmix)
			, Listener(MakeShared<FSubmixRmsListener, ESPMode::ThreadSafe>())
		{
			check(AudioDevice.IsValid());
			AudioDevice->RegisterSubmixBufferListener(Listener, InSubmix);
		}

		~FScopedSubmixRmsListener()
		{
			if (AudioDevice.IsValid() && Submix.IsValid())
			{
				AudioDevice->UnregisterSubmixBufferListener(Listener, *Submix);
			}
		}

		FScopedSubmixRmsListener(const FScopedSubmixRmsListener&) = delete;
		FScopedSubmixRmsListener& operator=(const FScopedSubmixRmsListener&) = delete;

		FSubmixRmsListener& Get() const { return *Listener; }

	private:
		FAudioDeviceHandle AudioDevice;
		TWeakObjectPtr<USoundSubmix> Submix;
		TSharedRef<FSubmixRmsListener, ESPMode::ThreadSafe> Listener;
	};
}
