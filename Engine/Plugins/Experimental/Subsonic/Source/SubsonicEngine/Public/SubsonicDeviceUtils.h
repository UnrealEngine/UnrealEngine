// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "SubsonicExecutor.h"

#define UE_API SUBSONICENGINE_API

namespace UE::Subsonic
{
	// Stops and drops every subscriber-held component and generator source on the given device,
	// executor-scoped and globally scoped alike. Whole-device and indiscriminate: it has no notion of
	// which executor asked, so a caller sharing the device takes the state of everything else on it
	// with it. Only safe from a caller that holds the device exclusively.
	UE_INTERNAL UE_API void ResetDeviceSubscriberState(::Audio::FDeviceId DeviceId);

	// Utility to find an audio device subsystem from an executor scope key. Free function here
	// in SubsonicEngine to keep SubsonicCore free of AudioDevice dependencies.
	template <typename SubsystemType>
	SubsystemType* FindDeviceSubsystem(const Core::FExecutorScopeKey& InKey)
	{
		const FAudioDevice* AudioDevice = nullptr;
		if (const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
		{
			if (InKey.DeviceId == INDEX_NONE)
			{
				AudioDevice = DeviceManager->GetMainAudioDeviceRaw();
			}
			else
			{
				AudioDevice = DeviceManager->GetAudioDeviceRaw(InKey.DeviceId);
			}
		}

		if (AudioDevice)
		{
			return AudioDevice->GetSubsystem<SubsystemType>();
		}

		return nullptr;
	}
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
