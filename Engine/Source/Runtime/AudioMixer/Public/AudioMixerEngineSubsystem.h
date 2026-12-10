// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/AudioEngineSubsystem.h"

#include "AudioMixerEngineSubsystem.generated.h"

namespace Audio
{
	class FMixerDevice;
	class FMixerSourceManager;
}

/**
 * UAudioMixerEngineSubsystem
 * Base class for audio engine subsystems that need access to the AudioMixer device and source manager.
 * Splits the AudioMixer-typed accessors off the Engine-side UAudioEngineSubsystem so Engine does not
 * depend on the AudioMixer module.
 */
UCLASS(Abstract, MinimalAPI)
class UAudioMixerEngineSubsystem : public UAudioEngineSubsystem
{
	GENERATED_BODY()

public:

	/** Return a mutable version of the source manager associated with the owning device handle */
	AUDIOMIXER_API Audio::FMixerSourceManager* GetMutableSourceManager();

	/** Return the source manager associated with the owning device handle */
	AUDIOMIXER_API const Audio::FMixerSourceManager* GetSourceManager() const;

	/** Return a mutable version of the mixer device from the owning device handle */
	AUDIOMIXER_API Audio::FMixerDevice* GetMutableMixerDevice();

	/** Return the mixer device from the owning device handle */
	AUDIOMIXER_API const Audio::FMixerDevice* GetMixerDevice() const;
};
