// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioModulationDestination.h"

#include "AudioDeviceHandle.h"
#include "AudioModulation.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioModulationDestination)


namespace AudioModulation::DestinationPrivate
{
	FAudioDeviceHandle GetAudioDevice(const UAudioModulationDestination& InDestination)
	{
		if (GEngine)
		{
			if (GEngine->UseSound())
			{
				UWorld* World = GEngine->GetWorldFromContextObject(&InDestination, EGetWorldErrorMode::ReturnNull);
				if (World && World->bAllowAudioPlayback && !World->IsNetMode(NM_DedicatedServer))
				{
					return World->GetAudioDevice();
				}
				else
				{
					return GEngine->GetMainAudioDevice();
				}
			}
		}

		return { };
	}

	FAudioModulationManager* GetModulationManager(const UAudioModulationDestination& InDestination)
	{
		FAudioDeviceHandle AudioDevice = DestinationPrivate::GetAudioDevice(InDestination);
		if (AudioDevice.IsValid() && AudioDevice->IsModulationPluginEnabled())
		{
			if (IAudioModulationManager* ModulationInterface = AudioDevice->ModulationInterface.Get())
			{
				return static_cast<FAudioModulationManager*>(ModulationInterface);
			}
		}

		return nullptr;
	}

#if UE_AUDIO_PROFILERTRACE_ENABLED
	// The trace owner name must be a resolvable asset path, so favor the owning Blueprint asset over the runtime subobject path
	FString GetTraceOwnerPathName(const UAudioModulationDestination& InDestination)
	{
		for (const UObject* Outer = InDestination.GetOuter(); Outer != nullptr; Outer = Outer->GetOuter())
		{
			const UClass* const OuterClass = Outer->GetClass();
			if (!OuterClass->IsNative())
			{
#if WITH_EDITORONLY_DATA
				if (OuterClass->ClassGeneratedBy)
				{
					return OuterClass->ClassGeneratedBy->GetPathName();
				}
#endif // WITH_EDITORONLY_DATA

				return OuterClass->GetPathName();
			}
		}

		return InDestination.GetPathName();
	}
#endif // UE_AUDIO_PROFILERTRACE_ENABLED
} // AudioModulation::DestinationPrivate

bool UAudioModulationDestination::ClearModulator()
{
	if (Modulator)
	{
		Modulator = nullptr;
		Destination.SetModulators(TSet<const USoundModulatorBase*>{ });

#if UE_AUDIO_PROFILERTRACE_ENABLED
		Destination.TraceDeactivate();
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

		return true;
	}

	return false;
}

const USoundModulatorBase* UAudioModulationDestination::GetModulator() const
{
	return Modulator;
}

float UAudioModulationDestination::GetValue() const
{
	using namespace AudioModulation;

	if (Modulator)
	{
		if (FAudioModulationManager* Modulation = DestinationPrivate::GetModulationManager(*this))
		{
			const uint32 ModulatorId = Modulator->GetUniqueID();
			const float Value = Modulation->GetModulatorValueThreadSafe(ModulatorId);

#if UE_AUDIO_PROFILERTRACE_ENABLED
			Destination.TraceActivateAndUpdate(MakeArrayView(&ModulatorId, 1), Value);
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

			return Value;
		}
	}

#if UE_AUDIO_PROFILERTRACE_ENABLED
	Destination.TraceDeactivate();
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

	return 1.0f;
}

void UAudioModulationDestination::PostInitProperties()
{
	using namespace AudioModulation;

	Super::PostInitProperties();

	if (UAudioModulationDestination::StaticClass()->GetDefaultObject() == this)
	{
		return;
	}

	FAudioDeviceHandle AudioDevice = DestinationPrivate::GetAudioDevice(*this);
	if (AudioDevice.IsValid())
	{
		constexpr bool bIsBuffered = false;
		Destination.Init(AudioDevice.GetDeviceID(), bIsBuffered);

#if UE_AUDIO_PROFILERTRACE_ENABLED
		Destination.SetTraceOwnerInfo(Audio::EModulationDestinationOwnerType::BlueprintDestination, GetUniqueID(), DestinationPrivate::GetTraceOwnerPathName(*this), TEXT("Value"));

		// GetValue traces values from the thread-safe modulator value map, which stores them in normalized space
		constexpr bool bTraceValueNormalized = true;
		Destination.SetTraceValueNormalized(bTraceValueNormalized);
#endif // UE_AUDIO_PROFILERTRACE_ENABLED
	}
}

bool UAudioModulationDestination::SetModulator(const USoundModulatorBase* InModulator)
{
	if (InModulator == Modulator)
	{
		return true;
	}

	if (InModulator)
	{
		Modulator = InModulator;
		Destination.SetModulators(TSet<const USoundModulatorBase*>{ InModulator });
		return true;
	}

	return ClearModulator();
}
