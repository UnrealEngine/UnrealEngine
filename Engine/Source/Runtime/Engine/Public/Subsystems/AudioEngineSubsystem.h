// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDeviceManager.h"
#include "Subsystem.h"
#include "SubsystemCollection.h"
#include "AudioEngineSubsystem.generated.h"

// Forward Declarations
class FAudioDevice;

/**
 * UAudioSubsystemCollectionRoot
 * Root UObject used to anchor UAudioEngineSubsystems to the FAudioDevice
 */
UCLASS(MinimalAPI)
class UAudioSubsystemCollectionRoot final : public UObject
{
	GENERATED_BODY()

public:

	/** Set the ID of the owning audio device */
	void inline SetAudioDeviceID(Audio::FDeviceId DeviceID) { OwningDeviceID = DeviceID; }

	/** Get the ID of the owning audio device */
	Audio::FDeviceId GetAudioDeviceID() const { return OwningDeviceID; }

protected:

	Audio::FDeviceId OwningDeviceID = Audio::FDeviceId(INDEX_NONE);
};

/**
 * UAudioEngineSubsystem
 * Base class for auto instanced and initialized systems that share the lifetime of the audio device
 */
UCLASS(Abstract, MinimalAPI)
class UAudioEngineSubsystem : public USubsystem
{
	GENERATED_BODY()

public:

	ENGINE_API UAudioEngineSubsystem();

	//~ Begin USubsystem Interface
	virtual bool ShouldRequireModuleLoadedForCreation() const override { return true; }
	//~ End USubsystem Interface

	/**
	 * Override to get an update call during AudioDevice::Update
	 *  Note: This call will happen on the audio thread
	 */
	virtual void Update() {}

	/** Returns the owning audio device Id */
	ENGINE_API virtual Audio::FDeviceId GetAudioDeviceId() const final;

	/** Returns the owning audio device handle */
	ENGINE_API virtual FAudioDeviceHandle GetAudioDeviceHandle() const final;

	/** Start an audio bus identified by its owning object id. Overridden by the audio bus subsystem; no-op by default. */
	virtual void StartAudioBusById(uint32 InBusId, const FString& InAudioBusName, int32 InNumChannels, bool bInIsAutomatic) {}

	/** Stop an audio bus identified by its owning object id. Overridden by the audio bus subsystem; no-op by default. */
	virtual void StopAudioBusById(uint32 InBusId) {}

	/** Reinitialize the project's default audio buses. Overridden by the audio bus subsystem; no-op by default. */
	virtual void InitDefaultAudioBuses() {}
};

/**
 * FAudioSubsystemCollection - Subsystem collection specifically targeting UAudioEngineSubsystems
 */
class FAudioSubsystemCollection : public FSubsystemCollection<UAudioEngineSubsystem>
{
public:

	template<class ArgType>
	void ForEachSubsystem(TFunctionRef<bool(ArgType*)> InFunction) const
	{
		UClass* ArgClass = nullptr;
		if constexpr (TIsIInterface<ArgType>::Value)
		{
			ArgClass = ArgType::UClassType::StaticClass();
		}
		else
		{
			ArgClass = ArgType::StaticClass();
		}

		ForEachSubsystemOfClass(ArgClass, [Function=MoveTemp(InFunction)](USubsystem* Subsystem)
		{
			Function(CastChecked<ArgType>(Subsystem));
		});
	}
};

