// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataProviders/AudioToolkitSampleSources.h"

#include "AudioBusSubsystem.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioWidgetToolkitLog.h"
#include "DSP/Dsp.h"
#include "Engine/World.h"
#include "ISubmixBufferListener.h"
#include "Logging/LogMacros.h"
#include "Sound/AudioBus.h"
#include "Sound/SoundSubmix.h"

#include <atomic>

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitSampleSourcesPrivate
	{
		// Thread-safe hand-off from the audio render thread (OnNewSubmixBuffer) to the game thread (PopAudio).
		class FAudioToolkitSubmixListener final : public ISubmixBufferListener
		{
		public:
			FAudioToolkitSubmixListener()
			{
				// Sized generously so the game-thread drain never overflows between ticks (worst case ~8ch @ 96kHz for ~1s).
				Buffer.SetCapacity(8 * 96000);
			}

			// ISubmixBufferListener interface overrides
			virtual void OnNewSubmixBuffer(const USoundSubmix* InOwningSubmix, float* InAudioData, int32 InNumSamples, int32 InNumChannels, const int32 InSampleRate, double InAudioClock) override
			{
				NumChannels.store(InNumChannels);
				SampleRate.store(InSampleRate);

				// Push drops samples if the buffer is full.
				Buffer.Push(InAudioData, static_cast<uint32>(InNumSamples));
			}

			virtual const FString& GetListenerName() const override
			{
				static const FString Name = TEXT("AudioToolkitSubmixSampleSource");
				return Name;
			}

			int32 PopAudio(TArray<float>& OutSamples)
			{
				const int32 NumAvailable = static_cast<int32>(Buffer.Num());

				if (NumAvailable <= 0)
				{
					return 0;
				}

				OutSamples.SetNumUninitialized(NumAvailable, EAllowShrinking::No);

				return Buffer.Pop(OutSamples.GetData(), static_cast<uint32>(NumAvailable));
			}

			int32 GetNumChannels() const { return NumChannels.load(); }
			int32 GetSampleRate() const { return SampleRate.load(); }

		private:
			::Audio::TCircularAudioBuffer<float> Buffer;

			std::atomic<int32> NumChannels { 0 };
			std::atomic<int32> SampleRate { 0 };
		};

		// Downcasts the base listener pointer to the concrete type. Callers must check Listener.IsValid() first.
		FAudioToolkitSubmixListener* GetTypedListener(const TSharedPtr<ISubmixBufferListener, ESPMode::ThreadSafe>& InListener)
		{
			return static_cast<FAudioToolkitSubmixListener*>(InListener.Get());
		}

		// Resolves the mixer device from the handle, or null when no device is available.
		::Audio::FMixerDevice* GetMixerDevice(const FAudioDeviceHandle& InAudioDeviceHandle)
		{
			if (!InAudioDeviceHandle.IsValid())
			{
				return nullptr;
			}

			return static_cast<::Audio::FMixerDevice*>(InAudioDeviceHandle.GetAudioDevice());
		}

		// Resolves the audio bus subsystem from the handle, or null when the mixer device is unavailable.
		UAudioBusSubsystem* GetAudioBusSubsystem(const FAudioDeviceHandle& InAudioDeviceHandle)
		{
			::Audio::FMixerDevice* const MixerDevice = GetMixerDevice(InAudioDeviceHandle);

			if (MixerDevice == nullptr)
			{
				return nullptr;
			}

			return MixerDevice->GetSubsystem<UAudioBusSubsystem>();
		}
	}

	FAudioToolkitBusSampleSource::FAudioToolkitBusSampleSource(UWorld* const InWorld, UAudioBus* const InAudioBus)
	{
		if (InWorld == nullptr || InAudioBus == nullptr)
		{
			UE_LOGF(LogAudioWidgetToolkit, Warning, "FAudioToolkitBusSampleSource: null World or AudioBus; bus visualization disabled.");
			return;
		}

		AudioDeviceHandle = InWorld->GetAudioDevice();

		::Audio::FMixerDevice* const MixerDevice = AudioToolkitSampleSourcesPrivate::GetMixerDevice(AudioDeviceHandle);

		if (MixerDevice == nullptr)
		{
			UE_LOGF(LogAudioWidgetToolkit, Warning, "FAudioToolkitBusSampleSource: no valid audio mixer device; bus visualization disabled.");
			return;
		}

		AudioBusWeak = InAudioBus;
		AudioBusId   = InAudioBus->GetUniqueID();
		SampleRate   = static_cast<int32>(MixerDevice->GetSampleRate());
	}

	FAudioToolkitBusSampleSource::~FAudioToolkitBusSampleSource()
	{
		PatchOutput = nullptr;

		// During engine shutdown the audio device manager may already be gone.
		// Reset the handle without routing through the (now-null) manager so its own destructor does not trip an ensure.
		if (FAudioDeviceManager::Get() == nullptr)
		{
			AudioDeviceHandle.Reset();
			return;
		}

		Stop();
	}

	void FAudioToolkitBusSampleSource::Start()
	{
		if (bStarted)
		{
			return;
		}

		bStarted = RebuildPatchOutput();
	}

	void FAudioToolkitBusSampleSource::Stop()
	{
		if (!bStarted)
		{
			return;
		}

		bStarted = false;
		PatchOutput = nullptr;

		TObjectPtr<UAudioBusSubsystem> const AudioBusSubsystem = AudioToolkitSampleSourcesPrivate::GetAudioBusSubsystem(AudioDeviceHandle);

		if (AudioBusSubsystem != nullptr)
		{
			// Stops the bus even if something else started it; coordinating shared buses is the owner's responsibility.
			AudioBusSubsystem->StopAudioBus(::Audio::FAudioBusKey(AudioBusId));
		}
	}

	bool FAudioToolkitBusSampleSource::RebuildPatchOutput()
	{
		TObjectPtr<UAudioBus> const AudioBus = AudioBusWeak.Get();

		if (AudioBus == nullptr)
		{
			return false;
		}

		::Audio::FMixerDevice* const MixerDevice = AudioToolkitSampleSourcesPrivate::GetMixerDevice(AudioDeviceHandle);

		if (MixerDevice == nullptr)
		{
			return false;
		}

		TObjectPtr<UAudioBusSubsystem> const AudioBusSubsystem = MixerDevice->GetSubsystem<UAudioBusSubsystem>();

		if (AudioBusSubsystem == nullptr)
		{
			return false;
		}

		NumChannels = AudioBus->GetNumChannels();

		const ::Audio::FAudioBusKey AudioBusKey(AudioBusId);

		AudioBusSubsystem->StartAudioBus(AudioBusKey, AudioBus->GetPathName(), NumChannels, false);

		const int32 NumFramesPerBuffer = MixerDevice->GetNumOutputFrames();
		PatchOutput = AudioBusSubsystem->AddPatchOutputForAudioBus(AudioBusKey, NumFramesPerBuffer, NumChannels);

		return PatchOutput.IsValid();
	}

	int32 FAudioToolkitBusSampleSource::PopAudio(TArray<float>& OutSamples)
	{
		if (!bStarted)
		{
			return 0;
		}

		// An editor asset re-save restarts the bus and orphans our patch output; rebuild when the patch goes stale or the channel count changes.
		TObjectPtr<const UAudioBus> const AudioBus = AudioBusWeak.Get();

		const bool bPatchStale = !PatchOutput.IsValid() || PatchOutput->IsInputStale();

		if (AudioBus && (bPatchStale || AudioBus->GetNumChannels() != NumChannels))
		{
			RebuildPatchOutput();
		}

		if (!PatchOutput.IsValid())
		{
			return 0;
		}

		const int32 NumAvailable = PatchOutput->GetNumSamplesAvailable();

		if (NumAvailable <= 0)
		{
			return 0;
		}

		OutSamples.SetNumUninitialized(NumAvailable, EAllowShrinking::No);

		const int32 NumPopped = PatchOutput->PopAudio(OutSamples.GetData(), NumAvailable, false);
		return FMath::Max(NumPopped, 0);
	}

	FAudioToolkitSubmixSampleSource::FAudioToolkitSubmixSampleSource(UWorld* const InWorld, USoundSubmix* const InSubmix)
	{
		if (InWorld == nullptr || InSubmix == nullptr)
		{
			UE_LOGF(LogAudioWidgetToolkit, Warning, "FAudioToolkitSubmixSampleSource: null World or Submix; submix visualization disabled.");
			return;
		}

		AudioDeviceHandle = InWorld->GetAudioDevice();

		if (!AudioDeviceHandle.IsValid())
		{
			UE_LOGF(LogAudioWidgetToolkit, Warning, "FAudioToolkitSubmixSampleSource: no valid audio device; submix visualization disabled.");
			return;
		}

		SubmixWeak = InSubmix;
		Listener   = MakeShared<AudioToolkitSampleSourcesPrivate::FAudioToolkitSubmixListener>();
	}

	FAudioToolkitSubmixSampleSource::~FAudioToolkitSubmixSampleSource()
	{
		// During engine shutdown the audio device manager may already be gone.
		// Reset the handle without routing through the (now-null) manager so its own destructor does not trip an ensure.
		if (FAudioDeviceManager::Get() == nullptr)
		{
			AudioDeviceHandle.Reset();
			return;
		}

		Stop();
	}

	void FAudioToolkitSubmixSampleSource::Start()
	{
		if (bStarted || !Listener.IsValid() || !AudioDeviceHandle.IsValid())
		{
			return;
		}

		TObjectPtr<USoundSubmix> const Submix = SubmixWeak.Get();

		if (Submix == nullptr)
		{
			return;
		}

		FAudioDevice* AudioDevice = AudioDeviceHandle.GetAudioDevice();
		if (AudioDevice == nullptr)
		{
			return;
		}

		AudioDevice->RegisterSubmixBufferListener(Listener.ToSharedRef(), *Submix);
		bStarted = true;
	}

	void FAudioToolkitSubmixSampleSource::Stop()
	{
		if (!bStarted)
		{
			return;
		}

		bStarted = false;

		if (!Listener.IsValid() || !AudioDeviceHandle.IsValid())
		{
			return;
		}

		FAudioDevice* AudioDevice = AudioDeviceHandle.GetAudioDevice();
		if (AudioDevice == nullptr)
		{
			return;
		}

		TObjectPtr<USoundSubmix> const Submix = SubmixWeak.Get();

		if (Submix != nullptr)
		{
			AudioDevice->UnregisterSubmixBufferListener(Listener.ToSharedRef(), *Submix);
		}
	}

	int32 FAudioToolkitSubmixSampleSource::PopAudio(TArray<float>& OutSamples)
	{
		if (!Listener.IsValid())
		{
			return 0;
		}

		return AudioToolkitSampleSourcesPrivate::GetTypedListener(Listener)->PopAudio(OutSamples);
	}

	int32 FAudioToolkitSubmixSampleSource::GetNumChannels() const
	{
		if (!Listener.IsValid())
		{
			return 0;
		}

		return AudioToolkitSampleSourcesPrivate::GetTypedListener(Listener)->GetNumChannels();
	}

	int32 FAudioToolkitSubmixSampleSource::GetSampleRate() const
	{
		if (!Listener.IsValid())
		{
			return 0;
		}

		return AudioToolkitSampleSourcesPrivate::GetTypedListener(Listener)->GetSampleRate();
	}
}
