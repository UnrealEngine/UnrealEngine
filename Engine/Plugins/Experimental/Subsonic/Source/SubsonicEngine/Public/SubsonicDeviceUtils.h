// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "SubsonicExecutor.h"

namespace UE::Subsonic
{
	// The device with DeviceId, or the main device for INDEX_NONE. Null when there is none.
	inline const FAudioDevice* FindAudioDevice(::Audio::FDeviceId DeviceId)
	{
		const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
		if (!DeviceManager)
		{
			return nullptr;
		}

		if (DeviceId == INDEX_NONE)
		{
			return DeviceManager->GetMainAudioDeviceRaw();
		}

		return DeviceManager->GetAudioDeviceRaw(DeviceId);
	}

	// Utility to find an audio device subsystem from an executor scope key. Free function here
	// in SubsonicEngine to keep SubsonicCore free of AudioDevice dependencies.
	template <typename SubsystemType>
	SubsystemType* FindDeviceSubsystem(const Core::FExecutorScopeKey& InKey)
	{
		const FAudioDevice* AudioDevice = FindAudioDevice(InKey.DeviceId);
		if (AudioDevice)
		{
			return AudioDevice->GetSubsystem<SubsystemType>();
		}

		return nullptr;
	}
} // namespace UE::Subsonic
