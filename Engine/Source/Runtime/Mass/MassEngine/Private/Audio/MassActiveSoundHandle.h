// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "Audio/MassEngineActiveSoundFragments.h"
#include "UObject/NameTypes.h"

class FAudioDevice;
class USoundBase;
class UWorld;
struct FAudioParameter;
struct FMassEntityManager;

namespace UE::MassEngine::ActiveSound
{
	/**
	 * The audio device every audio pass of this entity manager starts sounds on, or null for a world without one.
	 * Derived from the manager rather than from a processor's world so the create and destroy sides can never disagree.
	 * Falls back to the engine's main device the way UAudioComponent::GetAudioDevice does, so a world that never got its own still plays.
	 */
	FAudioDevice* GetAudioDevice(const FMassEntityManager& EntityManager);
}

namespace UE::MassEngine
{
	/**
	 * One entity's live sound, addressed the way the audio device addresses a UAudioComponent's: by audio component id.
	 *
	 * Nothing here holds the FActiveSound.
	 * The device owns it from the moment AddNewActiveSound takes it, and can virtualize, realize or destroy it at any time, so the id is the only handle that stays valid.
	 * Every FAudioDevice call keyed on the id resolves through AudioComponentIDToActiveSoundMap,
	 * which the device fills from AddNewActiveSound and never from UAudioComponent, so all of it works with no component behind the id.
	 *
	 * The id is created once, on the first Start, and kept for the entity's lifetime across stops and replays,
	 * exactly as a UAudioComponent keeps the id it took in its constructor.
	 * That keeps the device's per-id concurrency and multiple-instance bookkeeping attached to the entity rather than to one playback.
	 */
	struct FActiveSoundHandle
	{
		/**
		 * Starts a sound for this entity, creating the id on the first call.
		 * The id is also what the sound reports as its owner, so a USoundConcurrency rule limited to an owner applies per entity, as it applies per actor for a UAudioComponent.
		 * A null Assets.Sound leaves the handle untouched and reports false, matching UAudioComponent::PlayInternal bailing on no sound.
		 */
		bool Start(FAudioDevice& AudioDevice, UWorld* World, const FTransform& Transform, const FMassActiveSoundFragment& AudioFragment
			, const FMassActiveSoundAssetsFragment& AssetsFragment, TArray<FAudioParameter> Parameters);

		/**
		 * Stops every sound still playing under this entity's id.
		 * The id itself is kept for a later Start.
		 */
		void Stop(FAudioDevice& AudioDevice) const;

		/** Moves the sound to a new position. */
		void SetTransform(FAudioDevice& AudioDevice, const FTransform& Transform) const;

		/**
		 * Applies the volume, pitch and priority of AudioFragment to the sound already playing.
		 * A cleared priority override reverts to the sound asset's priority, which a null AssetsFragment leaves untouched.
		 */
		void ApplyPlaybackSettings(FAudioDevice& AudioDevice, const FMassActiveSoundFragment& AudioFragment
			, const FMassActiveSoundAssetsFragment* AssetsFragment) const;

		/**
		 * Pushes audio parameter values to the live sound's transmitter.
		 * Sound is the asset the parameters belong to.
		 * It prunes the ones it does not declare, as ISoundParameterControllerInterface does.
		 */
		void SetParameters(FAudioDevice& AudioDevice, USoundBase* Sound, TArray<FAudioParameter> Parameters) const;

		/** Fires each named trigger parameter once, in order. */
		void FireTriggers(FAudioDevice& AudioDevice, USoundBase* Sound, TConstArrayView<FName> TriggerNames) const;

		/** Whether an id has been created, which is also whether a sound was ever started for this entity. */
		bool HasStarted() const
		{
			return AudioComponentID != UE::MassEngine::ActiveSound::NoAudioComponentID;
		}

		uint64 GetAudioComponentID() const
		{
			return AudioComponentID;
		}

	private:
		/** NoAudioComponentID until the first Start creates one. */
		uint64 AudioComponentID = UE::MassEngine::ActiveSound::NoAudioComponentID;
	};
} // UE::MassEngine
