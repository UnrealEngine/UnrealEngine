// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicSubmixAnalyzerRack.h"

#include "AudioAnalyzerRack.h"
#include "AudioBusSubsystem.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioMixerSubmix.h"
#include "AudioThread.h"
#include "Sound/AudioBus.h"
#include "Sound/SoundSubmix.h"
#include "SubsonicCoreLog.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"


namespace UE::Subsonic::Editor
{
	namespace SubmixAnalyzerRackPrivate
	{
		TSharedRef<AudioWidgets::FAudioAnalyzerRack> CreateAnalyzerRack()
		{
			// The layout name scopes the rack's saved unit arrangement to this editor. No editor
			// settings class is supplied, so the individual units keep their own defaults.
			const AudioWidgets::FAudioAnalyzerRack::FRackConstructParams Params
			{
				.TabManagerLayoutName = TEXT("SubsonicEventCollectionEditor_FAudioAnalyzerRack_v0"),
			};

			return MakeShared<AudioWidgets::FAudioAnalyzerRack>(Params);
		}

		const ::Audio::FMixerDevice* FindMixerDevice(::Audio::FDeviceId AudioDeviceId)
		{
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			if (!DeviceManager)
			{
				return nullptr;
			}

			// Only the mixer device exposes submix instances and the audio bus subsystem. The flag is
			// raised by that class's own hardware init and is what makes the downcast safe: the base
			// class has one other subclass, and a device manager configured for it would otherwise
			// hand back a pointer that is reinterpreted rather than converted.
			const FAudioDevice* AudioDevice = DeviceManager->GetAudioDeviceRaw(AudioDeviceId);
			if (!AudioDevice || !AudioDevice->bAudioMixerModuleLoaded)
			{
				return nullptr;
			}

			return static_cast<const ::Audio::FMixerDevice*>(AudioDevice);
		}
	} // namespace SubmixAnalyzerRackPrivate

	FSubsonicSubmixAnalyzerRack::FSubsonicSubmixAnalyzerRack(::Audio::FDeviceId InAudioDeviceId)
		: AnalyzerRack(SubmixAnalyzerRackPrivate::CreateAnalyzerRack())
		, AudioDeviceId(InAudioDeviceId)
	{
		SetMonitoredSubmix(GetDefaultSubmix());
	}

	FSubsonicSubmixAnalyzerRack::~FSubsonicSubmixAnalyzerRack()
	{
		StopMonitoring();

		// Emptied while the rack is still whole, so the units and the tab manager backing that content
		// outlive its teardown. A host that is still up keeps an empty box in its place.
		if (const TSharedPtr<SBox> ContentBox = HostedContentBox.Pin())
		{
			ContentBox->SetContent(SNullWidget::NullWidget);
		}
	}

	USoundSubmix* FSubsonicSubmixAnalyzerRack::GetDefaultSubmix() const
	{
		const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		if (!DeviceManager)
		{
			return nullptr;
		}

		const FAudioDevice* AudioDevice = DeviceManager->GetAudioDeviceRaw(AudioDeviceId);
		if (!AudioDevice)
		{
			return nullptr;
		}

		// Resolved through the base virtual so a mixer device answers with its own main submix. The
		// base implementation has no submix to return and answers with the class default instead,
		// which is not something that can be monitored.
		USoundSubmix& MainSubmix = AudioDevice->GetMainSubmixObject();
		if (&MainSubmix == USoundSubmix::StaticClass()->GetDefaultObject<USoundSubmix>())
		{
			return nullptr;
		}

		return &MainSubmix;
	}

	USoundSubmix* FSubsonicSubmixAnalyzerRack::GetMonitoredSubmix() const
	{
		return MonitoredSubmix.Get();
	}

	TSharedRef<SWidget> FSubsonicSubmixAnalyzerRack::MakeWidget(TSharedRef<SDockTab> InOwnerTab, const FSpawnTabArgs& InSpawnTabArgs)
	{
		const TSharedRef<SBox> ContentBox = SNew(SBox)
		[
			AnalyzerRack->CreateWidget(InOwnerTab, InSpawnTabArgs)
		];

		HostedContentBox = ContentBox;

		return ContentBox;
	}

	void FSubsonicSubmixAnalyzerRack::SetAudioDeviceId(::Audio::FDeviceId InAudioDeviceId)
	{
		if (AudioDeviceId == InAudioDeviceId)
		{
			return;
		}

		StopMonitoring();
		AudioDeviceId = InAudioDeviceId;

		// A submix instance belongs to the device that built it, so the one being monitored is not the
		// same object on the incoming device. Retargeted to that device's own main output rather than
		// carried across.
		SetMonitoredSubmix(GetDefaultSubmix());
	}

	void FSubsonicSubmixAnalyzerRack::SetMonitoredSubmix(USoundSubmix* InSoundSubmix)
	{
		MonitoredSubmix = InSoundSubmix;
		StartMonitoring();
	}

	void FSubsonicSubmixAnalyzerRack::StartMonitoring()
	{
		StopMonitoring();

		USoundSubmix* SoundSubmix = MonitoredSubmix.Get();
		if (!SoundSubmix)
		{
			return;
		}

		const ::Audio::FMixerDevice* MixerDevice = SubmixAnalyzerRackPrivate::FindMixerDevice(AudioDeviceId);
		if (!MixerDevice)
		{
			return;
		}

		::Audio::FMixerSubmixWeakPtr MixerSubmixWeakPtr = MixerDevice->GetSubmixInstance(SoundSubmix);
		if (!MixerSubmixWeakPtr.IsValid())
		{
			// A submix asset only gains an instance once its registration reaches the audio thread.
			UE_LOGF(LogSubsonic, Warning, "Submix '%ls' has no instance on the Subsonic preview audio device and cannot be analyzed.", *SoundSubmix->GetName());
			return;
		}

		const int32 NumDeviceChannels = MixerDevice->GetNumDeviceChannels();
		if (NumDeviceChannels <= 0)
		{
			return;
		}

		AnalyzerRack->Init(NumDeviceChannels, AudioDeviceId);
		AnalyzerRack->StartProcessing();
		bIsProcessing = true;

		const UAudioBus* AudioBus = AnalyzerRack->GetAudioBus();
		if (!AudioBus)
		{
			// Processing into a bus that does not exist is silence the meters cannot be told apart from
			// a quiet submix, so the rack is put back rather than left running against nothing.
			UE_LOGF(LogSubsonic, Warning,
				"Analyzer rack for submix '%ls' produced no audio bus and cannot be patched.",
				*SoundSubmix->GetName());
			StopMonitoring();
			return;
		}

		UAudioBusSubsystem* AudioBusSubsystem = MixerDevice->GetSubsystem<UAudioBusSubsystem>();
		if (!AudioBusSubsystem)
		{
			UE_LOGF(LogSubsonic, Warning,
				"Subsonic preview audio device has no audio bus subsystem, so submix '%ls' cannot be analyzed.",
				*SoundSubmix->GetName());
			StopMonitoring();
			return;
		}

		const ::Audio::FAudioBusKey AudioBusKey(AudioBus->GetUniqueID());
		const int32 AudioBusNumChannels = AudioBus->GetNumChannels();
		const int32 NumOutputFrames = MixerDevice->GetNumOutputFrames();

		RegisteredAudioBusId = AudioBusKey.ObjectId;
		RegisteredMixerSubmix = MixerSubmixWeakPtr;

		FAudioThread::RunCommandOnAudioThread([AudioBusSubsystem, MixerSubmixWeakPtr, AudioBusKey, AudioBusNumChannels, NumOutputFrames]()
		{
			if (::Audio::FMixerSubmixPtr MixerSubmix = MixerSubmixWeakPtr.Pin(); MixerSubmix.IsValid())
			{
				MixerSubmix->RegisterAudioBus(AudioBusKey,
					AudioBusSubsystem->AddPatchInputForAudioBus(AudioBusKey, NumOutputFrames, AudioBusNumChannels));
			}
		});
	}

	void FSubsonicSubmixAnalyzerRack::StopMonitoring()
	{
		if (RegisteredAudioBusId.IsSet())
		{
			const ::Audio::FAudioBusKey AudioBusKey(RegisteredAudioBusId.GetValue());
			const ::Audio::FMixerSubmixWeakPtr MixerSubmixWeakPtr = RegisteredMixerSubmix;
			RegisteredAudioBusId.Reset();
			RegisteredMixerSubmix.Reset();

			FAudioThread::RunCommandOnAudioThread([MixerSubmixWeakPtr, AudioBusKey]()
			{
				if (::Audio::FMixerSubmixPtr MixerSubmix = MixerSubmixWeakPtr.Pin(); MixerSubmix.IsValid())
				{
					MixerSubmix->UnregisterAudioBus(AudioBusKey);
				}
			});
		}

		if (bIsProcessing)
		{
			AnalyzerRack->StopProcessing();
			bIsProcessing = false;
		}
	}
} // namespace UE::Subsonic::Editor
