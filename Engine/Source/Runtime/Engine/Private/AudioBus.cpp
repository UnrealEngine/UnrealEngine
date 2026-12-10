// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Sound/AudioBus.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Subsystems/AudioEngineSubsystem.h"
#include "Engine/Engine.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioBus)

FAudioBusProxy::FAudioBusProxy(UAudioBus* InAudioBus)
{
	if (InAudioBus)
	{
		AudioBusId = InAudioBus->GetUniqueID();
		NumChannels = InAudioBus->GetNumChannels();
		TypeHash = ::GetTypeHash(InAudioBus);
	}
}


UAudioBus::UAudioBus(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UAudioBus::BeginDestroy()
{
	Super::BeginDestroy();

	if (!GEngine)
	{
		return;
	}

	// Make sure we stop all audio bus instances on all devices if this object is getting destroyed
	uint32 AudioBusId = GetUniqueID();

	FAudioDeviceManager* AudioDeviceManager = GEngine->GetAudioDeviceManager();
	if (AudioDeviceManager)
	{
		TArray<FAudioDevice*> AudioDevices = AudioDeviceManager->GetAudioDevices();
		for (FAudioDevice* AudioDevice : AudioDevices)
		{
			int32 NumSubsystems = 0;
			AudioDevice->ForEachSubsystem<UAudioEngineSubsystem>([AudioBusId, &NumSubsystems](UAudioEngineSubsystem* Subsystem)
			{
				Subsystem->StopAudioBusById(AudioBusId);
				++NumSubsystems;
			});
			ensureMsgf(NumSubsystems > 0, TEXT("No UAudioEngineSubsystem on audio device to stop audio bus"));
		}
	}
}

#if WITH_EDITOR
void UAudioBus::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (!PropertyChangedEvent.Property)
	{
		return;
	}

	const FName PropertyName = PropertyChangedEvent.Property->GetFName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UAudioBus, AudioBusChannels))
	{
		if (FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
		{
			DeviceManager->IterateOverAllDevices([BusId = GetUniqueID(), Name = GetPathName(), NumChannels = AudioBusChannels](Audio::FDeviceId, FAudioDevice* InDevice)
			{
				int32 NumSubsystems = 0;
				InDevice->ForEachSubsystem<UAudioEngineSubsystem>([BusId, &Name, NumChannels, &NumSubsystems](UAudioEngineSubsystem* Subsystem)
				{
					Subsystem->StopAudioBusById(BusId);
					Subsystem->StartAudioBusById(BusId, Name, (int32)NumChannels + 1, false /* bInIsAutomatic */);
					++NumSubsystems;
				});
				ensureMsgf(NumSubsystems > 0, TEXT("No UAudioEngineSubsystem on audio device to start audio bus"));
			});
		}
	}
}
#endif // WITH_EDITOR

TSharedPtr<Audio::IProxyData> UAudioBus::CreateProxyData(const Audio::FProxyDataInitParams& InitParams)
{
	return MakeShared<FAudioBusProxy>(this);
}

