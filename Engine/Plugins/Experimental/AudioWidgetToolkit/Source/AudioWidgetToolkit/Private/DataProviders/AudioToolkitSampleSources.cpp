// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitSampleSources.h"

#include "AudioBusSubsystem.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioWidgetToolkitLog.h"
#include "DSP/Dsp.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ISubmixBufferListener.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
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
				// The buffer holds no format per sample, so a format change counts as a drop and PopAudio discards the old-format
				// samples with it. Counted before the new format is stored, so a pop that reads the new format also sees the drop,
				// and again after, so a reader that took the first count while the old format still showed resets once more.
				const int32 PreviousNumChannels = NumChannels.load();
				const int32 PreviousSampleRate = SampleRate.load();
				const bool bFormatChanged = (PreviousNumChannels > 0 && PreviousNumChannels != InNumChannels) || (PreviousSampleRate > 0 && PreviousSampleRate != InSampleRate);

				if (bFormatChanged)
				{
					NumDroppedBuffers.fetch_add(1);
				}

				NumChannels.store(InNumChannels);
				SampleRate.store(InSampleRate);

				if (bFormatChanged)
				{
					NumDroppedBuffers.fetch_add(1);
				}

				// A buffer that does not fit is dropped whole, so the samples kept stay frame-aligned; PopAudio reports the gap.
				if (Buffer.Remainder() < static_cast<uint32>(InNumSamples))
				{
					NumDroppedBuffers.fetch_add(1);

					return;
				}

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
			uint32 GetNumDroppedBuffers() const { return NumDroppedBuffers.load(); }

		private:
			::Audio::TCircularAudioBuffer<float> Buffer;

			std::atomic<int32> NumChannels { 0 };
			std::atomic<int32> SampleRate { 0 };
			std::atomic<uint32> NumDroppedBuffers { 0 };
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

		// Returns au.PatchBufferBlocks, the number of blocks FMixerDevice::MakePatch sizes a patch by. Read by name: the mixer
		// keeps the value private.
		int32 GetPatchBufferBlocks()
		{
			constexpr int32 DefaultPatchBufferBlocks = 3;

			const IConsoleVariable* const PatchBufferBlocksCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.PatchBufferBlocks"));

			return PatchBufferBlocksCVar ? FMath::Max(1, PatchBufferBlocksCVar->GetInt()) : DefaultPatchBufferBlocks;
		}

		// Returns the sample capacity of the patch FMixerDevice::MakePatch builds for InFrames frames; RebuildPatchOutput ensures it matches the real patch.
		int32 ComputePatchCapacitySamples(const int32 InFrames, const int32 InNumFramesPerMixerBuffer, const int32 InNumChannels, const int32 InPatchBufferBlocks)
		{
			const int32 MaxFrames = FMath::Max(InFrames, InNumFramesPerMixerBuffer);
			const int32 MinFrames = FMath::Min(InFrames, InNumFramesPerMixerBuffer);

			return InPatchBufferBlocks * InFrames * FMath::DivideAndRoundUp(MaxFrames, MinFrames) * InNumChannels;
		}

		// Returns the frame count to request for a bus patch that holds about one second, so a game-thread hitch drops nothing.
		// FMixerDevice::MakePatch holds au.PatchBufferBlocks * InFrames * ceil(InFrames / InNumOutputFrames) frames,
		// so a request of K mixer buffers holds about au.PatchBufferBlocks * K * K of them.
		int32 ComputeBusPatchRequestFrames(const int32 InNumOutputFrames, const int32 InSampleRate, const int32 InPatchBufferBlocks)
		{
			if (InNumOutputFrames <= 0)
			{
				return InNumOutputFrames;
			}

			const int32 NumBuffersPerRequestSquared = FMath::DivideAndRoundUp(FMath::Max(InSampleRate, 1), InPatchBufferBlocks * InNumOutputFrames);
			const int32 NumBuffersPerRequest        = FMath::Max(1, FMath::CeilToInt32(FMath::Sqrt(static_cast<float>(NumBuffersPerRequestSquared))));

			return NumBuffersPerRequest * InNumOutputFrames;
		}

		// Returns a frame count near InNumRequestFrames whose bus patch does not hold a whole number of mixer buffers, or INDEX_NONE
		// when none is found. The bus builds its patch with MakePatch, and a patch not yet connected has its whole capacity free.
		int32 FindPartialBufferPatchRequestFrames(const int32 InNumRequestFrames, const int32 InNumFramesPerMixerBuffer, const int32 InNumChannels, const int32 InPatchBufferBlocks)
		{
			const int32 NumBufferSamples = InNumFramesPerMixerBuffer * InNumChannels;

			if (NumBufferSamples <= 0)
			{
				return INDEX_NONE;
			}

			// The request is whole mixer buffers, so its patch is too. One extra frame changes that unless the buffer size divides
			// au.PatchBufferBlocks times the factor MakePatch rounds up; one more buffer changes that factor.
			for (const int32 NumExtraFrames : { 1, InNumFramesPerMixerBuffer + 1 })
			{
				const int32 NumCandidateFrames = InNumRequestFrames + NumExtraFrames;

				if (ComputePatchCapacitySamples(NumCandidateFrames, InNumFramesPerMixerBuffer, InNumChannels, InPatchBufferBlocks) % NumBufferSamples != 0)
				{
					return NumCandidateFrames;
				}
			}

			return INDEX_NONE;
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
		MarkDiscontinuity();

		TObjectPtr<UAudioBusSubsystem> const AudioBusSubsystem = AudioToolkitSampleSourcesPrivate::GetAudioBusSubsystem(AudioDeviceHandle);

		if (AudioBusSubsystem != nullptr && bStartedAudioBus)
		{
			AudioBusSubsystem->StopAudioBus(::Audio::FAudioBusKey(AudioBusId));
		}

		bStartedAudioBus = false;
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

		MarkDiscontinuity();

		NumChannels = AudioBus->GetNumChannels();
		NumFramesPerMixerBuffer = MixerDevice->GetNumOutputFrames();

		const ::Audio::FAudioBusKey AudioBusKey(AudioBusId);

		// A bus that is already running belongs to whoever started it, so Stop() leaves it running.
		if (!AudioBusSubsystem->IsAudioBusActive(AudioBusKey))
		{
			AudioBusSubsystem->StartAudioBus(AudioBusKey, AudioBus->GetPathName(), NumChannels, false);
			bStartedAudioBus = true;
		}

		const int32 PatchBufferBlocks = AudioToolkitSampleSourcesPrivate::GetPatchBufferBlocks();
		const int32 NumRequestFrames = AudioToolkitSampleSourcesPrivate::ComputeBusPatchRequestFrames(NumFramesPerMixerBuffer, SampleRate, PatchBufferBlocks);
		const int32 NumPartialBufferRequestFrames = AudioToolkitSampleSourcesPrivate::FindPartialBufferPatchRequestFrames(NumRequestFrames, NumFramesPerMixerBuffer, NumChannels, PatchBufferBlocks);

		const bool bFoundPartialBufferRequest = NumPartialBufferRequestFrames != INDEX_NONE;

		PatchOutput = AudioBusSubsystem->AddPatchOutputForAudioBus(AudioBusKey, bFoundPartialBufferRequest ? NumPartialBufferRequestFrames : NumRequestFrames, NumChannels);
		PatchAddedSeconds = FPlatformTime::Seconds();
		bPatchConnected = false;

		// A patch holding a whole number of mixer buffers can fill exactly with nothing dropped, so PopAudio could not tell a full patch from a drop.
		// Read from the patch, not the copied formula: the bus pushes whole buffers, so the free room keeps the capacity's remainder.
		const int32 NumBufferSamples = NumFramesPerMixerBuffer * NumChannels;
		bCountShowsDrops = PatchOutput.IsValid() && NumBufferSamples > 0 && PatchOutput->GetNumSamplesOverhead() % NumBufferSamples != 0;
		ensureMsgf(!PatchOutput.IsValid() || bCountShowsDrops == bFoundPartialBufferRequest, TEXT("FMixerDevice::MakePatch sized the bus patch differently from ComputePatchCapacitySamples; update it to match."));

		return PatchOutput.IsValid();
	}

	void FAudioToolkitBusSampleSource::MarkDiscontinuity()
	{
		// A capture that delivered nothing needs no reset, so a patch replaced before the audio thread connects it keeps the count.
		if (bPatchDelivered)
		{
			++DiscontinuityCount;
			bPatchDelivered = false;
		}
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

		bPatchConnected = bPatchConnected || !bPatchStale;

		// A new patch reads as stale until the audio thread connects it, so it gets a while before it is replaced.
		constexpr double MaxSecondsAwaitingConnection = 1.0;
		const bool bAwaitingConnection = PatchOutput.IsValid() && !bPatchConnected && FPlatformTime::Seconds() - PatchAddedSeconds < MaxSecondsAwaitingConnection;

		// The restarted capture waits for the next pop, so a reader sees the new discontinuity count before its first samples.
		if (AudioBus && ((bPatchStale && !bAwaitingConnection) || AudioBus->GetNumChannels() != NumChannels))
		{
			RebuildPatchOutput();

			return 0;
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

		// The bus pushes one whole mixer buffer per render and each pop takes everything counted, so with nothing dropped the
		// patch holds whole buffers. A full patch keeps the front of the push it cannot take whole, so when its capacity is not
		// a whole number of buffers, a drop leaves a count that is not either; one cut short after this count is caught at the
		// next pop. Only when au.PatchBufferBlocks is a multiple of the mixer buffer size is no such patch found; then less than
		// one buffer of room may mean a drop. The popped audio may straddle the gap, so it is discarded and the gap is reported
		// as a capture restart.
		const int32 NumBufferSamples = NumFramesPerMixerBuffer * NumChannels;
		const bool bMayHaveDropped = bCountShowsDrops ? NumAvailable % NumBufferSamples != 0 : PatchOutput->GetNumSamplesOverhead() < NumBufferSamples;
		const int32 NumPopped = PatchOutput->PopAudio(OutSamples.GetData(), NumAvailable, false);

		if (NumPopped <= 0)
		{
			return 0;
		}
		else if (bMayHaveDropped)
		{
			// A push that landed after the count may have been cut short, so what is left goes with the gap. The pop freed
			// room, so every later push is whole.
			const int32 NumLeft = PatchOutput->GetNumSamplesAvailable();

			if (NumLeft > 0)
			{
				OutSamples.SetNumUninitialized(NumLeft, EAllowShrinking::No);
				PatchOutput->PopAudio(OutSamples.GetData(), NumLeft, false);
			}

			MarkDiscontinuity();

			return 0;
		}

		bPatchDelivered = true;

		return NumPopped;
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

		// Until the audio thread runs the queued unregister, the old listener can still receive pre-Stop buffers, so a restart
		// captures into a fresh listener. Every Start counts a discontinuity, so a nonzero count means the listener has been used.
		if (DiscontinuityCount > 0)
		{
			Listener = MakeShared<AudioToolkitSampleSourcesPrivate::FAudioToolkitSubmixListener>();
			NumDroppedBuffersSeen = 0;
		}

		++DiscontinuityCount;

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
		++DiscontinuityCount;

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
		// Stop already reported the end of the capture, so what the listener still holds is left for the next Start to drop.
		if (!bStarted || !Listener.IsValid())
		{
			return 0;
		}

		AudioToolkitSampleSourcesPrivate::FAudioToolkitSubmixListener* const TypedListener = AudioToolkitSampleSourcesPrivate::GetTypedListener(Listener);

		const int32 NumPopped = TypedListener->PopAudio(OutSamples);

		// Read after the pop, so a drop before any popped sample is seen here. The popped audio may straddle the gap, so it is
		// discarded and the gap is reported as a capture restart.
		const uint32 NumDroppedBuffers = TypedListener->GetNumDroppedBuffers();

		if (NumDroppedBuffers != NumDroppedBuffersSeen)
		{
			// Buffers pushed after the pop's count may come from before the gap, so what is left goes with it. The pop freed
			// room, so nothing is dropped after it.
			TypedListener->PopAudio(OutSamples);

			NumDroppedBuffersSeen = NumDroppedBuffers;
			++DiscontinuityCount;

			return 0;
		}

		return NumPopped;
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
