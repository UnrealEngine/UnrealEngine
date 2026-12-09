// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Containers/Map.h"
#include "Math/Transform.h"
#include "Sound/SoundAttenuation.h"
#include "SubsonicExecutor.h"

#define UE_API SUBSONICENGINE_API

// Forward Declarations
class UWorld;

namespace UE::Subsonic
{
	// The attenuation shapes of one Sound action sound, where it plays.
	struct FSubsonicSoundAttenuationShapes
	{
		FTransform Transform;
		TMultiMap<EAttenuationShape::Type, FBaseAttenuationSettings::AttenuationShapeDetails> ShapeDetails;
	};

	// Appends an entry for each Sound action sound playing in World on the device (the main device for INDEX_NONE) with
	// attenuation to draw, as UAudioComponent::CollectAttenuationShapesForVisualization collects a component's, Sound Cue
	// attenuation nodes included. Sounds in other worlds, configured but never played, already finished, or not
	// spatialized contribute nothing.
	UE_INTERNAL UE_API void CollectSoundAttenuationShapes(::Audio::FDeviceId DeviceId, const UWorld* World, TArray<FSubsonicSoundAttenuationShapes>& OutShapes);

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

#undef UE_API // SUBSONICENGINE_API
