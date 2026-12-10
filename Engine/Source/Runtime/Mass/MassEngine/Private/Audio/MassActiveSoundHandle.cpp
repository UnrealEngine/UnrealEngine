// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Audio/MassActiveSoundHandle.h"

#include "ActiveSound.h"
#include "Audio/MassEngineActiveSoundFragments.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "IAudioParameterTransmitter.h"
#include "Mass/EntityManager.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundConcurrency.h"

namespace UE::MassEngine::ActiveSound
{
	FAudioDevice* GetAudioDevice(const FMassEntityManager& EntityManager)
	{
		const UWorld* World = EntityManager.GetWorld();
		if (!World)
		{
			return nullptr;
		}

		if (FAudioDevice* WorldAudioDevice = World->GetAudioDeviceRaw())
		{
			return WorldAudioDevice;
		}
		return GEngine ? GEngine->GetMainAudioDeviceRaw() : nullptr;
	}
}

namespace UE::MassEngine::ActiveSound::Private
{
	/**
	 * The name every componentless Mass sound reports as its audio component name.
	 * Only the audio debug and log surfaces read it, and they read nothing else off a component that is not there.
	 */
	static const FName MassAudioComponentName = FName(TEXT("MassAudioEntity"));

	/**
	 * Takes the next value of the counter UAudioComponent creates its ids from, under the lock UAudioComponent takes to do it.
	 * The map itself is left alone: there is no component to register, and every engine site that resolves one from an id tolerates finding none.
	 */
	uint64 CreateAudioComponentID()
	{
		UE::TScopeLock Lock(UAudioComponent::AudioIDToComponentMapLock);
		return ++UAudioComponent::AudioComponentIDCounter;
	}

	/** The attenuation settings the sound plays with, resolved the way UAudioComponent::GetAttenuationSettingsToApply resolves them. */
	const FSoundAttenuationSettings* GetAttenuationSettingsToApply(const FMassActiveSoundAssetsFragment& AssetsFragment)
	{
		if (AssetsFragment.AttenuationSettings)
		{
			return &AssetsFragment.AttenuationSettings->Attenuation;
		}
		return AssetsFragment.Sound ? AssetsFragment.Sound->GetAttenuationSettingsToApply() : nullptr;
	}
}

bool UE::MassEngine::FActiveSoundHandle::Start(FAudioDevice& AudioDevice, UWorld* World, const FTransform& Transform, const FMassActiveSoundFragment& AudioFragment
	, const FMassActiveSoundAssetsFragment& AssetsFragment, TArray<FAudioParameter> Parameters)
{
	if (!AssetsFragment.Sound)
	{
		return false;
	}

	if (AudioComponentID == UE::MassEngine::ActiveSound::NoAudioComponentID)
	{
		AudioComponentID = UE::MassEngine::ActiveSound::Private::CreateAudioComponentID();
	}

	const TSharedRef<FActiveSound> NewActiveSoundRef = MakeShared<FActiveSound>();
	FActiveSound& NewActiveSound = NewActiveSoundRef.Get();

	// The id stands in for the whole component identity, owner included: the entity is the owner-limited concurrency bucket, as the actor is for a UAudioComponent.
	NewActiveSound.SetComponentlessAudioComponentID(AudioComponentID, UE::MassEngine::ActiveSound::Private::MassAudioComponentName);
	NewActiveSound.SetWorld(World);
	NewActiveSound.SetSound(AssetsFragment.Sound);
	if (AssetsFragment.Concurrency)
	{
		NewActiveSound.ConcurrencySet.Add(AssetsFragment.Concurrency);
	}

	NewActiveSound.SetVolume(AudioFragment.VolumeMultiplier);
	NewActiveSound.SetPitch(AudioFragment.PitchMultiplier);
	NewActiveSound.Priority = AudioFragment.bOverridePriority ? AudioFragment.Priority : AssetsFragment.Sound->Priority;
	NewActiveSound.SubtitlePriority = AssetsFragment.Sound->GetSubtitlePriority();

	// True with no component behind the id: FSubtitleManager::QueueSubtitles falls through to the subtitle display when the id resolves to nothing.
	NewActiveSound.bHandleSubtitles = true;
	NewActiveSound.bLocationDefined = true;
	NewActiveSound.Transform = Transform;
	NewActiveSound.bAllowSpatialization = true;

	// The settings the sound plays with come from the attenuation asset, or from the sound asset when there is none.
	const FSoundAttenuationSettings* AttenuationSettingsToApply = UE::MassEngine::ActiveSound::Private::GetAttenuationSettingsToApply(AssetsFragment);
	float MaxDistance = 0.0f;
	float FocusFactor = 1.0f;
	AudioDevice.GetMaxDistanceAndFocusFactor(AssetsFragment.Sound, World, Transform.GetLocation(), AttenuationSettingsToApply, MaxDistance, FocusFactor);
	NewActiveSound.SetAttenuationSettingsAsset(AssetsFragment.AttenuationSettings);
	NewActiveSound.bHasAttenuationSettings = AttenuationSettingsToApply != nullptr;
	if (NewActiveSound.bHasAttenuationSettings)
	{
		NewActiveSound.AttenuationSettings = *AttenuationSettingsToApply;
		NewActiveSound.FocusData.PriorityScale = AttenuationSettingsToApply->GetFocusPriorityScale(AudioDevice.GetGlobalFocusSettings(), FocusFactor);
	}
	NewActiveSound.MaxDistance = MaxDistance;

	// The entity publishes one playback state, so a second sound under the same id would be unreachable: stopping it would stop both.
	AudioDevice.SetCanHaveMultipleActiveSounds(AudioComponentID, false);
	AudioDevice.AddNewActiveSound(NewActiveSoundRef, MoveTemp(Parameters));
	return true;
}

void UE::MassEngine::FActiveSoundHandle::Stop(FAudioDevice& AudioDevice) const
{
	if (AudioComponentID != UE::MassEngine::ActiveSound::NoAudioComponentID)
	{
		AudioDevice.StopActiveSound(AudioComponentID);
	}
}

void UE::MassEngine::FActiveSoundHandle::SetTransform(FAudioDevice& AudioDevice, const FTransform& Transform) const
{
	if (AudioComponentID == UE::MassEngine::ActiveSound::NoAudioComponentID)
	{
		return;
	}

	AudioDevice.SendCommandToActiveSounds(AudioComponentID, [Transform](FActiveSound& ActiveSound)
		{
			ActiveSound.bLocationDefined = true;
			ActiveSound.Transform = Transform;
		});
}

void UE::MassEngine::FActiveSoundHandle::ApplyPlaybackSettings(FAudioDevice& AudioDevice, const FMassActiveSoundFragment& AudioFragment
	, const FMassActiveSoundAssetsFragment* AssetsFragment) const
{
	if (AudioComponentID == UE::MassEngine::ActiveSound::NoAudioComponentID)
	{
		return;
	}

	// The same resolution as Start, so clearing the override mid-playback puts the asset's priority back on the live sound.
	const float Volume = AudioFragment.VolumeMultiplier;
	const float Pitch = AudioFragment.PitchMultiplier;
	TOptional<float> Priority;
	if (AudioFragment.bOverridePriority)
	{
		Priority = AudioFragment.Priority;
	}
	else if (AssetsFragment && AssetsFragment->Sound)
	{
		Priority = AssetsFragment->Sound->Priority;
	}
	AudioDevice.SendCommandToActiveSounds(AudioComponentID, [Volume, Pitch, Priority](FActiveSound& ActiveSound)
		{
			ActiveSound.SetVolume(Volume);
			ActiveSound.SetPitch(Pitch);
			if (Priority.IsSet())
			{
				ActiveSound.Priority = Priority.GetValue();
			}
		});
}

void UE::MassEngine::FActiveSoundHandle::SetParameters(FAudioDevice& AudioDevice, USoundBase* Sound, TArray<FAudioParameter> Parameters) const
{
	if (AudioComponentID == UE::MassEngine::ActiveSound::NoAudioComponentID || Parameters.IsEmpty())
	{
		return;
	}

	// The sound prunes the parameters it does not declare, so its transmitter never sees a name it has no input for.
	if (Sound)
	{
		Sound->InitParameters(Parameters, UE::MassEngine::ActiveSound::Private::MassAudioComponentName);
		if (Parameters.IsEmpty())
		{
			return;
		}
	}

	AudioDevice.SendCommandToActiveSounds(AudioComponentID, [Parameters = MoveTemp(Parameters)](FActiveSound& ActiveSound)
		{
			if (Audio::IParameterTransmitter* Transmitter = ActiveSound.GetTransmitter())
			{
				// Copied per active sound: the command can run for more than one and SetParameters consumes what it is given.
				TArray<FAudioParameter> ParametersForThisSound = Parameters;
				Transmitter->SetParameters(MoveTemp(ParametersForThisSound));
			}
		});
}

void UE::MassEngine::FActiveSoundHandle::FireTriggers(FAudioDevice& AudioDevice, USoundBase* Sound, const TConstArrayView<FName> TriggerNames) const
{
	if (AudioComponentID == UE::MassEngine::ActiveSound::NoAudioComponentID)
	{
		return;
	}

	for (const FName TriggerName : TriggerNames)
	{
		if (TriggerName.IsNone())
		{
			continue;
		}

		// One command per trigger rather than one array: a trigger is an event, and merging repeats of the same name would collapse them into one firing.
		SetParameters(AudioDevice, Sound, { FAudioParameter(TriggerName, EAudioParameterType::Trigger) });
	}
}
