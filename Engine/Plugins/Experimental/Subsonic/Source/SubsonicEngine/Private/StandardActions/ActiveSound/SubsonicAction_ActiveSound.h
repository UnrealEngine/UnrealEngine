// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Sound/SoundModulationDestination.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicActiveSoundModifierBase.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicPlayModes.h"
#include "SubsonicSoundContainer.h"
#include "UObject/ObjectPtr.h"

#include "SubsonicAction_ActiveSound.generated.h"


// Forward Declarations
class USoundAttenuation;
class USoundConcurrency;
class USoundWave;

namespace UE::Subsonic
{
	// The routing a Play Sound starts its sound with, which its modifiers set.
	struct FActiveSoundStartRouting
	{
		TObjectPtr<USoundAttenuation> Attenuation;
		TSet<TObjectPtr<USoundConcurrency>> Concurrency;
		FSoundModulationDefaultRoutingSettings ModulationRouting;
	};

	// One part of the routing a Play Sound starts its sound with, held in its Modifiers list as Modify Sound holds its own.
	// A later modifier of a kind replaces an earlier one.
	USTRUCT(meta = (Hidden))
	struct FActiveSoundPlayModifier
	{
		GENERATED_BODY()

		virtual ~FActiveSoundPlayModifier() = default;

		// Writes the modifier's part into Routing. A value a parameter can drive reads the one a binding on its path in
		// OwnerAction, under PathPrefix, the modifier's place in the list, has drive it from InContext; with no context, as
		// an audition's live edit has, the value as authored.
		virtual void ApplyTo(FActiveSoundStartRouting& Routing, const Core::FSubsonicEventActionBase& OwnerAction, FName PathPrefix, const Core::FExecutorContext* InContext) const
		{
		}
	};

	// Attenuates the sound by where the executor's parent is in the world. Without a place in a world, it is not
	// attenuated.
	//~ A parent with no transform to follow, or none in a world, leaves the sound unattenuated and unspatialized.
	//~ Reaches a playing sound live, which keeps whether it is spatialized from its start.
	USTRUCT(DisplayName = "Attenuation")
	struct FActiveSoundPlayModifier_Attenuation : public FActiveSoundPlayModifier
	{
		GENERATED_BODY()

		virtual void ApplyTo(FActiveSoundStartRouting& Routing, const Core::FSubsonicEventActionBase& OwnerAction, FName PathPrefix, const Core::FExecutorContext* InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundAttenuation> Attenuation;
	};

	// The concurrency the sound starts under. It cannot change once the sound starts.
	//~ FActiveSound settles it once, when it starts.
	USTRUCT(DisplayName = "Concurrency")
	struct FActiveSoundPlayModifier_Concurrency : public FActiveSoundPlayModifier
	{
		GENERATED_BODY()

		virtual void ApplyTo(FActiveSoundStartRouting& Routing, const Core::FSubsonicEventActionBase& OwnerAction, FName PathPrefix, const Core::FExecutorContext* InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		TSet<TObjectPtr<USoundConcurrency>> Concurrency;
	};

	// Each modulation destination's value, whether it is modulated, its modulators and how they combine with the sound's
	// own. Reaches a playing sound live.
	USTRUCT(DisplayName = "Modulation Routing")
	struct FActiveSoundPlayModifier_ModulationRouting : public FActiveSoundPlayModifier
	{
		GENERATED_BODY()

		virtual void ApplyTo(FActiveSoundStartRouting& Routing, const Core::FSubsonicEventActionBase& OwnerAction, FName PathPrefix, const Core::FExecutorContext* InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FSoundModulationDefaultRoutingSettings ModulationRouting;
	};

	// What Play Sound plays: one sound container, which holds how a play picks a sound and the values it plays it with
	// (see FSoundContainer), and the parameters set on a MetaSound.
	USTRUCT()
	struct FActiveSoundPlayContext
	{
		GENERATED_BODY()

		// Starts conformed: Sound mode with its one entry, empty, and the playback values GetSoundRules names.
		FActiveSoundPlayContext()
		{
			ConformSoundsToMode();
		}

		// What Play Sound plays from a container: what Play Source plays, a plain wave alone or picked by a selector,
		// or a MetaSound alone. It reads FSoundContainerPlaybackData from the container and
		// FSoundContainerEntryPlaybackData from each entry, except an entry's ReleaseTime: a sound has no
		// release. It cannot end a wave at a point in it either, so a timer ends an entry's window (see
		// FSubsonicActiveSoundInstance::StartWindowEnd).
		static const FSoundContainerRules& GetSoundRules();

		// Conforms Sounds to its mode under GetSoundRules (see FSoundContainer::Conform).
		void ConformSoundsToMode();

		// The sound Sound mode plays: its first entry's wave, loaded if it is not yet. Null in any other mode, as only Sound
		// mode plays a MetaSound, the one sound the store sets parameters on.
		USoundWave* GetSound() const;

#if WITH_EDITOR
		// As on FGeneratorSourceContext, against the sound GetSound returns.
		bool RemoveStaleParameters();
		void RepopulateInterfaceParameterMetadata();
#endif // WITH_EDITOR

		// One wave or MetaSound, or several waves to pick from each play, with the values they play with.
		//~ Sound mode: one entry, a wave or a MetaSound, with its window and fades. Selector mode: waves, each with its
		//~ own window and fades, and level, pitch and filter values that stack on the container's.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FSoundContainer Sounds;

		// Parameters set on a MetaSound that Sound mode plays. A wave ignores the store.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;
	};

	// Runs its modifiers, in order, on the sound its handle names, while one is there. It never starts a sound of its own.
	USTRUCT(MinimalAPI, DisplayName = "Modify Sound", meta = (Category = "Sound"))
	struct FSubsonicEventAction_ActiveSoundModify : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModify() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// The sound this modifies: the last one Play Sound started under the handle.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FActiveSoundHandle Handle;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TArray<TInstancedStruct<FSubsonicEventAction_ActiveSoundModifierBase>> Modifiers;
	};

	// Plays a sound under a name: one wave or MetaSound, or one of several waves picked each play.
	//~ Played straight on the audio device with no UAudioComponent: in Sound mode, a wave played with Context's
	//~ playback values, or a MetaSound with the parameters Context's store sets on it; in Selector mode, one of several
	//~ waves, picked each play and played with the container's playback values and the wave's own, stacked on them.
	//~ Each play is a new sound, which takes the handle from the last one: the trigger mode decides what becomes of
	//~ that one, and how many may play at once, and the playback mode whether a wave loops. The modifiers set the
	//~ routing the sound starts with.
	USTRUCT(MinimalAPI, DisplayName = "Play Sound", meta = (Category = "Sound"))
	struct FSubsonicEventAction_ActiveSoundPlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_ActiveSoundPlay() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

		// A playing sound takes the level, pitch and filters of the container's shared values and of its entries, and what
		// holds them, a MetaSound's inputs, and the attenuation. The window and the fade in shape only its start, and a
		// wave only the next play. The key says which (see SoundContainer::FLiveValueKey).
		virtual bool ObservesBoundValue(FName PropertyPath, uint32& OutKey) const override;

		// Brings each sound the action started under its handle that still plays, addressable or released, in line with the
		// bindings that changed: a wave's level, pitch and filters, moved by the random amounts its play picked (see
		// SoundContainer::FPlayLevelUpdater), a MetaSound's inputs, and the attenuation. A value its event passed stays.
		virtual void OnBoundValuesChanged(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext, TConstArrayView<Core::FObservedBindingChange> Changes) const override;

		// Action-relative binding path of Context's sound container, "Context.Sounds".
		static FName MakeSoundsPropertyPath();

		// Where the action's sound container is and what it plays from it, as the engine module registers them (see
		// SoundContainer::RegisterConsumer).
		static const FSoundContainerConsumer& GetSoundContainerConsumer();

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
		virtual void IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;

		// Shows TriggerMode and MaxCount unless the sound plays until stopped, which the next play stops: a wave its container
		// loops (see FSoundContainer::PlaybackMode), or a MetaSound that does not declare the OneShot interface. Both show
		// while a binding supplies the sound, as a play can get another kind of sound, or another playback mode.
		virtual bool IsPropertyVisible(FName PropertyName) const override;

		virtual void OnPostLoad() override;

		// Drops the parameters the Sound does not expose, which a Sound set outside the Inspector, such as from the card,
		// leaves behind, and the bindings that name an entry past the end of Context's container (see
		// SoundContainer::RemoveBindingsPastEntries).
		virtual bool OnPostEditChange(const Core::FActionHandle& InHandle, bool bInIsInteractive, UObject* InOuter) override;
#endif // WITH_EDITOR

	public:
		// The name the sound plays under. Later actions use the name to reach it.
		//~ Shown as "Name", as the card picks the sound.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding, DisplayName = "Name"))
		FActiveSoundHandle Handle;

		// What a play does when Max Count sounds already play under the name: Steal stops the oldest, and Limit skips
		// the play.
		//~ The next play stops a sound that plays until stopped instead, as nothing would address it again otherwise: a
		//~ looping wave, or a MetaSound that does not declare the OneShot interface.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicTriggerMode TriggerMode = ESubsonicTriggerMode::Limit;

		// The most sounds that can play at once under the name. With Steal, 1 plays one sound at a time.
		//~ Counts sounds playing to an end of their own, addressable or released.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding, ClampMin = "1", UIMin = "1"))
		int32 MaxCount = 4;

		// What plays, and the parameters set on a MetaSound.
		//~ SourceParametersSoundClass hides the MetaSound store while the sound is a wave, and a sound has no release
		//~ for the store to set.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (SourceParametersSoundClass = "/Script/MetasoundEngine.MetaSoundSource", HiddenSourceParameters = "ReleaseTime"))
		FActiveSoundPlayContext Context;

		// The attenuation, concurrency and modulation routing the sound starts with. A later modifier replaces an
		// earlier one of its kind.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ExcludeBaseStruct))
		TArray<TInstancedStruct<FActiveSoundPlayModifier>> Modifiers;
	};

	// Stops the sound its handle names. Sounds an earlier play released, such as One Shots, play out.
	USTRUCT(MinimalAPI, DisplayName = "Stop Sound", meta = (Category = "Sound"))
	struct FSubsonicEventAction_ActiveSoundStop : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_ActiveSoundStop() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// The sound this stops: the last one Play Sound started under the handle.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FActiveSoundHandle Handle;

		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (InlineEditConditionToggle, NoBinding))
		bool bOverrideReleaseTime = false;

		// Fade to silence this stop takes before the sound ends, as Stop Source's release does. Without it, or at zero, the
		// sound stops at once.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (EditCondition = "bOverrideReleaseTime", Units = "Seconds", ClampMin = "0"))
		float ReleaseTime = 0.0f;
	};
} // namespace UE::Subsonic
