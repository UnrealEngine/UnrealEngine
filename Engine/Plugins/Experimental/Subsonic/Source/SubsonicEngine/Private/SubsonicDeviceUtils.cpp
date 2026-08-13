// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicDeviceUtils.h"

#include "StandardEventSubscribers/AudioComponentEventSubscriber.h"
#include "StandardEventSubscribers/SubsonicGeneratorSourceSubscriber.h"


namespace UE::Subsonic
{
	void ResetDeviceSubscriberState(Audio::FDeviceId DeviceId)
	{
		const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		if (!DeviceManager)
		{
			return;
		}

		const FAudioDevice* AudioDevice = DeviceManager->GetAudioDeviceRaw(DeviceId);
		if (!AudioDevice)
		{
			return;
		}

		if (USubsonicAudioComponentSubscriber* ComponentSubscriber = AudioDevice->GetSubsystem<USubsonicAudioComponentSubscriber>())
		{
			ComponentSubscriber->RemoveAllComponents();
		}

		if (USubsonicGeneratorSourceSubscriber* GeneratorSubscriber = AudioDevice->GetSubsystem<USubsonicGeneratorSourceSubscriber>())
		{
			GeneratorSubscriber->StopAllSounds();
		}
	}
} // namespace UE::Subsonic
