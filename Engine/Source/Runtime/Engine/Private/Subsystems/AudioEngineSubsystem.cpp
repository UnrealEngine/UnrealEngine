// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Subsystems/AudioEngineSubsystem.h"
#include "AudioDeviceManager.h"
#include "Subsystems/Subsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioEngineSubsystem)

UAudioEngineSubsystem::UAudioEngineSubsystem()
	: USubsystem()
{
}

Audio::FDeviceId UAudioEngineSubsystem::GetAudioDeviceId() const
{
	const UAudioSubsystemCollectionRoot* SubsystemRoot = Cast<UAudioSubsystemCollectionRoot>(GetOuter());
	check(SubsystemRoot);

	return SubsystemRoot->GetAudioDeviceID();
}

FAudioDeviceHandle UAudioEngineSubsystem::GetAudioDeviceHandle() const
{
	Audio::FDeviceId DeviceId = GetAudioDeviceId();

	if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
	{
		return AudioDeviceManager->GetAudioDevice(DeviceId);
	}

	return FAudioDeviceHandle();
}

