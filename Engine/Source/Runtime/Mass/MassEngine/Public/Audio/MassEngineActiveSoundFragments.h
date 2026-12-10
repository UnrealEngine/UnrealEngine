// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioParameter.h"
#include "Containers/Array.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "MassEngineActiveSoundFragments.generated.h"

namespace UE::MassEngine::ActiveSound
{
	/** The audio component id of an entity that never started a sound, which every id-keyed device map reads as "no component". */
	inline constexpr uint64 NoAudioComponentID = 0;

	/** The play epoch before any play was published or applied. */
	inline constexpr uint32 InitialPlayEpoch = 0;
}

class USoundAttenuation;
class USoundBase;
class USoundConcurrency;

namespace UE::Mass::Signals
{
	/**
	 * The playback state or one of the playback settings on FMassActiveSoundFragment changed.
	 * The consumer starts or stops the entity's sound, and applies volume, pitch and priority to a live one.
	 */
	inline const FName ActiveSoundPlaybackChanged = FName(TEXT("ActiveSoundPlaybackChanged"));

	/**
	 * FMassActiveSoundParametersFragment changed: an audio parameter took a new value, or triggers are queued to fire.
	 * The consumer forwards both to the live sound's parameter transmitter and drains the queued triggers.
	 */
	inline const FName ActiveSoundParametersChanged = FName(TEXT("ActiveSoundParametersChanged"));
} // UE::Mass::Signals

/**
 * What the entity's sound should be doing.
 * The publisher folds the authored enabled state into this, the way the light path folds it into FMassLightFragment::bAffectsWorld:
 * a disabled sound publishes Stopped and keeps its fragments.
 */
UENUM()
enum class EMassActiveSoundPlayState : uint8
{
	Stopped,
	Playing
};

/**
 * Authored playback state of one sound entity.
 *
 * Everything here reaches the sound through the values UAudioComponent::PlayInternal derives from its own component state,
 * so an entity plays the same way a UAudioComponent playing the same asset would.
 */
USTRUCT()
struct FMassActiveSoundFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Audio)
	EMassActiveSoundPlayState PlayState = EMassActiveSoundPlayState::Stopped;

	/**
	 * Whether Priority below applies.
	 * When clear the sound asset's own priority does, as on a UAudioComponent.
	 * Declared here so it shares PlayState's padding.
	 */
	UPROPERTY(EditAnywhere, Category = Audio)
	uint8 bOverridePriority : 1 = false;

	/**
	 * Which play this state is, so a second play of an already playing entity is a new playback rather than the same one.
	 * The consumer restarts the sound when this moves while PlayState stays Playing, as UAudioComponent::PlayInternal restarts an active component.
	 * A sound that ended on its own leaves the consumer believing it still plays, and only this tells the next play apart from that belief.
	 */
	UPROPERTY(EditAnywhere, Category = Audio)
	uint32 PlayEpoch = UE::MassEngine::ActiveSound::InitialPlayEpoch;

	/** Matches UAudioComponent::VolumeMultiplier. */
	UPROPERTY(EditAnywhere, Category = Audio)
	float VolumeMultiplier = 1.0f;

	/** Matches UAudioComponent::PitchMultiplier. */
	UPROPERTY(EditAnywhere, Category = Audio)
	float PitchMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, Category = Audio)
	float Priority = 1.0f;

	/**
	 * Memberwise, so a publisher hands over only what moved: an unchanged republish still costs an archetype write and a signal.
	 * The size pin below catches a new member left out of the comparison.
	 */
	bool operator==(const FMassActiveSoundFragment& Other) const
	{
		return PlayState == Other.PlayState && PlayEpoch == Other.PlayEpoch && VolumeMultiplier == Other.VolumeMultiplier
			&& PitchMultiplier == Other.PitchMultiplier && Priority == Other.Priority && bOverridePriority == Other.bOverridePriority;
	}
};
static_assert(sizeof(FMassActiveSoundFragment) == 20, "FMassActiveSoundFragment changed; update its operator==");

/**
 * The assets one sound entity references, shared by value across every entity using the same set.
 *
 * A const shared fragment because it is the only per-entity storage FMassEntityManager::AddReferencedObjects reaches.
 * Per-entity fragments are invisible to it, so a TObjectPtr there would not keep the asset alive while the active sound holds it.
 * Changing any of these restarts the sound rather than updating it: FActiveSound captures the sound and the attenuation settings when it starts.
 */
USTRUCT()
struct FMassActiveSoundAssetsFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	/** Required: without it the entity has nothing to play and the create pass leaves it silent. */
	UPROPERTY(EditAnywhere, Category = Audio)
	TObjectPtr<USoundBase> Sound = nullptr;

	/** Unset plays unattenuated, matching a UAudioComponent with no attenuation settings and bOverrideAttenuation clear. */
	UPROPERTY(EditAnywhere, Category = Audio)
	TObjectPtr<USoundAttenuation> AttenuationSettings = nullptr;

	/** Unset falls back to the concurrency the sound asset itself declares, matching UAudioComponent::ConcurrencySet left empty. */
	UPROPERTY(EditAnywhere, Category = Audio)
	TObjectPtr<USoundConcurrency> Concurrency = nullptr;

	/**
	 * Memberwise, so a publisher swaps the shared value only when the set moved.
	 * The size pin below catches a new member left out.
	 */
	bool operator==(const FMassActiveSoundAssetsFragment& Other) const
	{
		return Sound == Other.Sound && AttenuationSettings == Other.AttenuationSettings && Concurrency == Other.Concurrency;
	}
};
static_assert(sizeof(FMassActiveSoundAssetsFragment) == 3 * sizeof(TObjectPtr<UObject>), "FMassActiveSoundAssetsFragment changed; update its operator==");

/**
 * The audio parameter values and the triggers still to fire for one sound entity.
 *
 * Separate from FMassActiveSoundFragment because a parameter-driven entity rewrites this every time a parameter changes,
 * while the playback state above is written once at scene entry and then only on play, stop or enable.
 *
 * Parameters holds the latest value of every parameter the publisher knows, so a sound restarting after a stop starts with the current values.
 * PendingTriggers is a queue the consumer drains: a trigger is an event, not a value, and firing it twice is not the same as firing it once.
 * The publisher empties it whenever it changes PlayState or PlayEpoch: the consumer fires what is queued on the sound it starts.
 *
 * The publisher owns the lifetime of any UObject an FAudioParameter refers to.
 * Per-entity fragments are invisible to FMassEntityManager::AddReferencedObjects, so an object parameter here is not kept alive by Mass.
 */
USTRUCT()
struct FMassActiveSoundParametersFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Audio)
	TArray<FAudioParameter> Parameters;

	UPROPERTY(EditAnywhere, Category = Audio)
	TArray<FName> PendingTriggers;
};

/**
 * FAudioParameter carries object proxies in a TArray<TSharedPtr<>>, so the fragment is not trivially copyable.
 * A raw memcpy still relocates it correctly: both arrays and every control block are heap-side.
 */
template<>
struct TMassFragmentTraits<FMassActiveSoundParametersFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

/**
 * Marks a sound entity whose create pass has run, whether or not it started a sound.
 * A plain tag: the create pass relies on the archetype-level exclusion, which a sparse tag would not give it.
 */
USTRUCT()
struct FMassActiveSoundCreatedTag : public FMassTag
{
	GENERATED_BODY()
};

/**
 * Marks a sound entity whose playback state has landed but whose authored play state has not been applied to the device yet.
 * The create pass attaches it with the playback state, and the start pass consumes it once the two are on the entity together.
 * No sound is ever started before the record that can stop it exists.
 * A plain tag: the start pass relies on the archetype-level exclusion, which a sparse tag would not give it.
 */
USTRUCT()
struct FMassActiveSoundStartPendingTag : public FMassTag
{
	GENERATED_BODY()
};
