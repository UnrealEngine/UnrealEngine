// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioMixerEngineSubsystem.h"
#include "AudioMixerDevice.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioMixerEngineSubsystem)

Audio::FMixerSourceManager* UAudioMixerEngineSubsystem::GetMutableSourceManager()
{
	Audio::FMixerDevice* MixerDevice = GetMutableMixerDevice();
	if (MixerDevice)
	{
		return MixerDevice->GetSourceManager();
	}
	return nullptr;
}

const Audio::FMixerSourceManager* UAudioMixerEngineSubsystem::GetSourceManager() const
{
	const Audio::FMixerDevice* MixerDevice = GetMixerDevice();
	if (MixerDevice)
	{
		return MixerDevice->GetSourceManager();
	}
	return nullptr;
}

Audio::FMixerDevice* UAudioMixerEngineSubsystem::GetMutableMixerDevice()
{
	Audio::FMixerDevice* MixerDevice = static_cast<Audio::FMixerDevice*>(GetAudioDeviceHandle().GetAudioDevice());
	return MixerDevice;
}

const Audio::FMixerDevice* UAudioMixerEngineSubsystem::GetMixerDevice() const
{
	const Audio::FMixerDevice* MixerDevice = static_cast<Audio::FMixerDevice*>(GetAudioDeviceHandle().GetAudioDevice());
	return MixerDevice;
}
