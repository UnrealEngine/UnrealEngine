// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Optional.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "SubsonicPlayModes.h"
#include "UObject/SoftObjectPtr.h"

#include "SubsonicSoundContainer.generated.h"

class UScriptStruct;
class USoundBase;
class USoundWave;
struct FSoftObjectPath;

#define UE_API SUBSONICENGINE_API

namespace UE::Subsonic
{
	// When a sound container's waves load.
	//~ See FSoundContainer.
	UENUM(BlueprintType)
	enum class ESubsonicSoundContainerLoadBehavior : uint8
	{
		// Loads a wave when a play picks it. A wave that is not loaded yet can delay that play.
		//~ The wave then stays loaded while the executor that played it is registered.
		OnExecution UMETA(DisplayName = "Load on Execution"),

		// Loads all the waves with the executor, rather than as plays pick them. A wave a parameter supplies loads when
		// a play picks it.
		//~ Each executor of the collection requests them all as it registers, without waiting for them, and lets them
		//~ go as it unregisters. A wave a binding supplies at a play loads as that play picks it, as no request can
		//~ know it.
		WithParent UMETA(DisplayName = "Load with Parent")
	};

	namespace Core
	{
		struct FExecutorContext;
		struct FObservedBindingChange;
		struct FSubsonicEventActionBase;
		struct FSubsonicEventCollectionDefinition;
		struct FSubsonicExecutor;

		namespace Validation
		{
			struct FSubsonicDataValidationContext;
		} // namespace Validation
	} // namespace Core

	struct FGeneratorSourceParameterStore;
	struct FSoundContainer;

	// Values a container holds for all of its entries. A consumer reads the subtype its rules name (see
	// FSoundContainerRules).
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden))
	struct FSoundContainerDataBase
	{
		GENERATED_BODY()
	};

	// Values one entry of a container holds for its own wave. A consumer reads the subtype its rules name.
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden))
	struct FSoundContainerEntryDataBase
	{
		GENERATED_BODY()
	};

	// The level, pitch and filter values a container applies to every wave it plays.
	//~ The built-in playback values (see BuiltInParameters). A value whose random offset is above zero moves by a
	//~ random amount within it, either way, at each play (see SoundContainer::RandomizeSharedValues); an offset of zero
	//~ leaves it where it is.
	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Playback")
	struct FSoundContainerPlaybackData : public FSoundContainerDataBase
	{
		GENERATED_BODY()

		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Decibels", UIMin = "-60", UIMax = "6"))
		float Volume = 0.0f;

		// How far a play can move Volume either way.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Decibels", ClampMin = "0", UIMax = "24"))
		float VolumeRandomOffset = 0.0f;

		// In semitones. Also changes playback speed, so each entry's times and fades pass faster or slower.
		//~ The window and fades are measured along the wave.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (UIMin = "-24", UIMax = "24"))
		float PitchShift = 0.0f;

		// In semitones: how far a play can move Pitch Shift either way.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, ClampMin = "0", UIMax = "24"))
		float PitchShiftRandomOffset = 0.0f;

		// Zero bypasses the filter.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float LowpassCutoff = 0.0f;

		// How far a play can move Lowpass Cutoff either way. A bypassed filter stays bypassed.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Hertz", ClampMin = "0", UIMax = "10000"))
		float LowpassCutoffRandomOffset = 0.0f;

		// Zero bypasses the filter.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float HighpassCutoff = 0.0f;

		// How far a play can move Highpass Cutoff either way. A bypassed filter stays bypassed.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Hertz", ClampMin = "0", UIMax = "4000"))
		float HighpassCutoffRandomOffset = 0.0f;

#if WITH_EDITORONLY_DATA
		// Whether the card shows each value's random offset while it is zero, as Randomize in the knob's menu leaves it. A
		// play reads only the offsets, so a cook drops these.
		UPROPERTY(meta = (NoBinding))
		bool bRandomizeVolume = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizePitchShift = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeLowpassCutoff = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeHighpassCutoff = false;
#endif // WITH_EDITORONLY_DATA
	};

	// One wave's start and stop times and fades, and level, pitch and filter values that combine with the container's.
	//~ The built-in playback values of one entry. Its level, pitch and filters stack on the container's (see
	//~ SoundContainer::StackDecibels and its siblings) wherever the consumer stacks them. A value whose random offset
	//~ is above zero moves by a random amount within it, either way, at each play (see
	//~ SoundContainer::RandomizeEntryValues); an offset of zero leaves it where it is.
	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Playback")
	struct FSoundContainerEntryPlaybackData : public FSoundContainerEntryDataBase
	{
		GENERATED_BODY()

		// Adds to the container's Volume.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Decibels", UIMin = "-60", UIMax = "6"))
		float Volume = 0.0f;

		// How far a play can move Volume either way.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Decibels", ClampMin = "0", UIMax = "24"))
		float VolumeRandomOffset = 0.0f;

		// In semitones. Adds to the container's Pitch Shift.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (UIMin = "-24", UIMax = "24"))
		float PitchShift = 0.0f;

		// In semitones: how far a play can move Pitch Shift either way.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, ClampMin = "0", UIMax = "24"))
		float PitchShiftRandomOffset = 0.0f;

		// Zero bypasses this filter. Otherwise the lower of this and the container's cutoff applies.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float LowpassCutoff = 0.0f;

		// How far a play can move Lowpass Cutoff either way. A bypassed filter stays bypassed.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Hertz", ClampMin = "0", UIMax = "10000"))
		float LowpassCutoffRandomOffset = 0.0f;

		// Zero bypasses this filter. Otherwise the higher of this and the container's cutoff applies.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float HighpassCutoff = 0.0f;

		// How far a play can move Highpass Cutoff either way. A bypassed filter stays bypassed.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Hertz", ClampMin = "0", UIMax = "4000"))
		float HighpassCutoffRandomOffset = 0.0f;

		// Where in the wave playback begins. Changing it after the sound starts has no effect.
		//~ Read at the onset, so a later write through Set Parameters has no effect.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float StartTime = 0.0f;

		// How far a play can move Start Time either way, keeping it before playback ends.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Seconds", ClampMin = "0"))
		float StartTimeRandomOffset = 0.0f;

		// Where in the wave playback ends. Zero plays to the end. A loop plays the whole wave, so it never applies.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float StopTime = 0.0f;

		// How far a play can move Stop Time either way, keeping it after Start Time. A Stop Time of zero stays zero.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Seconds", ClampMin = "0"))
		float StopTimeRandomOffset = 0.0f;

		// Fade in from Start Time. Changing it after the sound starts has no effect.
		//~ Shapes only the onset, so a later write through Set Parameters has no effect.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float AttackTime = 0.0f;

		// How far a play can move Attack Time either way, never below zero.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Seconds", ClampMin = "0"))
		float AttackTimeRandomOffset = 0.0f;

		// Fade out that ends at Stop Time, or at the end of the wave. Zero means no fade. A loop never fades.
		//~ The fade runs whether or not the sound is stopped.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float DecayTime = 0.0f;

		// How far a play can move Decay Time either way, never below zero.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Seconds", ClampMin = "0"))
		float DecayTimeRandomOffset = 0.0f;

		// Fade taken when the sound is stopped, unless the stop sets its own. Zero stops at once.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float ReleaseTime = 0.0f;

		// How far a play can move Release Time either way, never below zero.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta = (NoBinding, Units = "Seconds", ClampMin = "0"))
		float ReleaseTimeRandomOffset = 0.0f;

#if WITH_EDITORONLY_DATA
		// Whether the card shows each value's random offset while it is zero, as Randomize in the knob's menu leaves it. A
		// play reads only the offsets, so a cook drops these.
		UPROPERTY(meta = (NoBinding))
		bool bRandomizeVolume = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizePitchShift = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeLowpassCutoff = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeHighpassCutoff = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeStartTime = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeStopTime = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeAttackTime = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeDecayTime = false;

		UPROPERTY(meta = (NoBinding))
		bool bRandomizeReleaseTime = false;
#endif // WITH_EDITORONLY_DATA
	};

	// One wave of a container, and the values it holds for that wave.
	USTRUCT(MinimalAPI, BlueprintType)
	struct FSoundContainerEntry
	{
		GENERATED_BODY()

		// The wave this entry plays.
		//~ A plain SoundWave in the property editor's picker (ExactClass), as no selector plays a subclass such as a
		//~ MetaSound or a source bus. The card's and the Inspector's Sound mode pickers, which take a MetaSound alone,
		//~ set their own.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Subsonic", meta = (ExactClass))
		TSoftObjectPtr<USoundWave> SoundWave;

		// The values this entry plays its wave with.
		//~ The Inspector shows it as Parameters. Starts with the built-in playback values, as
		//~ FSoundContainer::ContainerData does.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Subsonic", meta = (ExcludeBaseStruct, DisplayName = "Parameters"))
		TInstancedStruct<FSoundContainerEntryDataBase> EntryData = TInstancedStruct<FSoundContainerEntryDataBase>::Make<FSoundContainerEntryPlaybackData>();
	};

	// The amounts a play moved its randomized level, pitch and filters by, either way (see SoundContainer::RandomizeSharedValues
	// and RandomizeEntryValues): zero for a value that does not randomize. A play keeps them, so a value a binding changes
	// during the play moves by the same amount, rather than by a new pick that would make it jump (see
	// SoundContainer::ApplyRandomDeltas).
	struct FSoundContainerRandomDeltas
	{
		float Volume = 0.0f;
		float PitchShift = 0.0f;
		float LowpassCutoff = 0.0f;
		float HighpassCutoff = 0.0f;
	};

	// What a play of a container started a sound with, through which a bound value that changes during the play brings the sound
	// in line (see Core::FSubsonicEventActionBase::OnBoundValuesChanged and SoundContainer::FPlayLevelUpdater): the action that
	// played, the entry it picked, the shared values and the entry's as the play resolved them, before the random amounts it
	// picked, and those amounts, so the sound keeps them. A value an execution read from its event stays as that execution read
	// it, as a later change reads only the bindings that changed.
	struct FSoundContainerPlay
	{
		// The action that played, for identity only and never read through: the memory it executed from, which stays put as an
		// edit moves the action within its event.
		const void* ActionId = nullptr;

		// The entry the play picked.
		int32 EntryIndex = INDEX_NONE;

		// Whether the sound plays with a MetaSound's inputs rather than the container's level, pitch and filters.
		bool bPlaysInputs = false;

		// Whether the entry's level, pitch and filters stack on the shared ones, as a selector's wave's do.
		bool bStacksEntryLevels = false;

		FSoundContainerPlaybackData Shared;
		FSoundContainerEntryPlaybackData Entry;
		FSoundContainerRandomDeltas SharedDeltas;
		FSoundContainerRandomDeltas EntryDeltas;
	};

	// Container shuffle state, including the order of the current pass, and how far plays have got through it.
	struct FSoundContainerShuffle
	{
		// The entry index, one of Candidates, the next play takes. EntryWaveKeys holds a key of the wave each entry of the
		// container names, by entry index (see SoundContainer::GetWaveKey). A pass takes each candidate once in random
		// order, and the next pass never starts with the wave that played last unless every candidate names it. A pass
		// follows the waves entries name, not positions: it goes on while every candidate is an entry it holds, naming the
		// wave it named as the pass began, passing over an entry that is not a candidate now, as when a binding takes its
		// wave away. A candidate it does not hold, or one that names another wave, as after an edit that moves entries or a
		// binding that swaps a wave, starts a new one. INDEX_NONE without candidates, which leaves the pass as it is:
		// nothing played, so it resumes when they return. A caller that sets a pick aside unplayed calls this on a copy, so
		// only a pick that plays moves the pass on.
		UE_INTERNAL UE_API int32 Next(TConstArrayView<int32> Candidates, TConstArrayView<uint32> EntryWaveKeys);

	private:
		// The pass: each entry index in the order it plays, with the key of the wave it named as the pass began.
		TArray<TPair<int32, uint32>> Order;
		int32 NextPosition = 0;

		// The key of the wave that played last; unset before the first play.
		TOptional<uint32> LastWaveKey;
	};

	// What a container consumer can play, and the data types it reads. A null member allows or changes nothing.
	struct FSoundContainerRules
	{
		// Whether the consumer plays Wave as the one entry of Sound mode.
		bool (*CanPlayAlone)(const USoundWave& Wave) = nullptr;

		// Whether the consumer plays Wave when a selector picks it.
		bool (*CanSelect)(const USoundWave& Wave) = nullptr;

		// The data types conforming gives the container and each entry it keeps (see FSoundContainer::Conform).
		const UScriptStruct* ContainerDataType = nullptr;
		const UScriptStruct* EntryDataType = nullptr;

		// Whether the consumer ends a wave at its entry's StopTime, fades it out over DecayTime, and releases it over
		// ReleaseTime when stopped. An editor leaves out a value its consumer does not apply.
		bool bAppliesWindowEnd = true;
		bool bAppliesFadeOut = true;
		bool bAppliesRelease = true;
	};

	// An action type that plays from a sound container it holds: where the container is, and the action's rules. The module
	// that owns the type registers it (see SoundContainer::RegisterConsumer), so an editor that cannot see the type can
	// still find both.
	struct FSoundContainerConsumer
	{
		// Action-relative binding path of the container, e.g. "Context.Sounds".
		FName ContainerPath;

		const FSoundContainerRules* Rules = nullptr;

#if WITH_EDITOR
		// Drops the parameters the action holds for a MetaSound that its sound no longer offers, after an edit of its sound
		// or its mode. Returns whether it dropped any. Unset for an action that holds none.
		TFunction<bool(Core::FSubsonicEventActionBase& Action)> RemoveStaleParameters;

		// Sends Action's authored values to the sound its name plays for Executor, as an audition hears a live edit of it.
		// Unset for an action whose sound takes no live values.
		TFunction<void(const Core::FSubsonicExecutor& Executor, const Core::FSubsonicEventActionBase& Action)> PushAuditionValues;
#endif // WITH_EDITOR
	};

	// How a play picks the entry it uses from a container. A hierarchy apart from the container's data: each subtype is
	// one mode, and a consumer passes its rules to the parts that depend on what it can play.
	USTRUCT(MinimalAPI)
	struct FSoundContainerMode
	{
		GENERATED_BODY()

		virtual ~FSoundContainerMode() = default;

		// Removes or empties in Entries what the mode never plays under Rules. An entry the mode keeps stays at its index, as
		// a binding on an entry names its index. Loads any wave it checks.
		UE_INTERNAL UE_API virtual void ConformEntries(TArray<FSoundContainerEntry>& Entries, const FSoundContainerRules& Rules) const;

		// The index into Entries of the entry a play uses; INDEX_NONE plays nothing. GetShuffleState returns the consumer's
		// shuffle for the action, for a mode that needs one.
		UE_INTERNAL UE_API virtual int32 PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const;

#if WITH_EDITOR
		// Warns about the entries the mode will not play under Rules. Loads any wave it checks. An entry whose wave
		// IsWaveBound says a binding can supply is left to the play, which sees the wave validation cannot.
		UE_INTERNAL UE_API virtual void IsDataValid(TConstArrayView<FSoundContainerEntry> Entries, const FSoundContainerRules& Rules, TFunctionRef<bool(int32 EntryIndex)> IsWaveBound, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const;
#endif // WITH_EDITOR
	};

	// Plays the container's one entry.
	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Sound")
	struct FSoundContainerMode_Sound : public FSoundContainerMode
	{
		GENERATED_BODY()

		// Keeps exactly one entry: the first, or a new empty one when there is none, so the values and bindings of Sound
		// mode's one sound always have an entry to live in.
		UE_INTERNAL UE_API virtual void ConformEntries(TArray<FSoundContainerEntry>& Entries, const FSoundContainerRules& Rules) const override;

		// The first entry while it holds a wave. Read the container through ResolveParameter first, so a wave a binding
		// supplies counts.
		UE_INTERNAL UE_API virtual int32 PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const override;

#if WITH_EDITOR
		UE_INTERNAL UE_API virtual void IsDataValid(TConstArrayView<FSoundContainerEntry> Entries, const FSoundContainerRules& Rules, TFunctionRef<bool(int32 EntryIndex)> IsWaveBound, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR
	};

	// Picks one of several entries each play. Each subtype is one selection rule, picking among the entries whose wave is
	// set; this base picks nothing, and the type picker lists only its subtypes.
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden), DisplayName = "Selector")
	struct FSoundContainerMode_Selector : public FSoundContainerMode
	{
		GENERATED_BODY()

		// Empties, in place, the entries whose wave Rules does not let a selector play. Empty entries stay, for the selector
		// to fill.
		UE_INTERNAL UE_API virtual void ConformEntries(TArray<FSoundContainerEntry>& Entries, const FSoundContainerRules& Rules) const override;

#if WITH_EDITOR
		UE_INTERNAL UE_API virtual void IsDataValid(TConstArrayView<FSoundContainerEntry> Entries, const FSoundContainerRules& Rules, TFunctionRef<bool(int32 EntryIndex)> IsWaveBound, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR

	protected:
		// The indices into Entries of those whose wave is set, the only entries a selector picks.
		UE_INTERNAL UE_API static TArray<int32, TInlineAllocator<16>> GetPickableIndices(TConstArrayView<FSoundContainerEntry> Entries);
	};

	// Any of the entries, each as likely as the others.
	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Random")
	struct FSoundContainerMode_Random : public FSoundContainerMode_Selector
	{
		GENERATED_BODY()

		UE_INTERNAL UE_API virtual int32 PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const override;
	};

	// Every entry once, in random order, then a new shuffle, which avoids starting with the wave that just played.
	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Shuffle")
	struct FSoundContainerMode_Shuffle : public FSoundContainerMode_Selector
	{
		GENERATED_BODY()

		// A new pass never begins with the wave that played last unless every entry names it, so a wave plays twice in a
		// row only when two entries name it and play back to back within a pass, or when no other wave is there to play. A
		// pass follows the waves the entries name, as the play reads them with their bindings applied, so an edit or a
		// binding that moves or swaps them starts a new pass, which does not begin with the wave that just played either.
		UE_INTERNAL UE_API virtual int32 PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const override;
	};

	// The waves an action can play, how each play picks one, and the levels they play with.
	//~ Picking. Mode picks the entry each play uses: Sound mode its one entry, a selection rule (Random, Shuffle) one
	//~ of several. The modes are a hierarchy of their own and need no playback data. A consumer passes its
	//~ FSoundContainerRules wherever what it can play matters: conforming the entries to the mode, and validating them.
	//~
	//~ Values. ContainerData holds what applies to every entry, and each entry's EntryData what applies to its own
	//~ wave; the consumer's rules name the types it reads, and conforming sets them. FSoundContainerPlaybackData and
	//~ FSoundContainerEntryPlaybackData carry the built-in playback values (see BuiltInParameters): level, pitch and
	//~ filters for every entry; each entry's window, fades and release; and per-entry level, pitch and filters a
	//~ consumer can stack on the shared ones (SoundContainer::StackDecibels and its siblings). Each value, shared or an
	//~ entry's, can randomize, so a play picks within a random offset of it either way
	//~ (SoundContainer::RandomizeSharedValues and RandomizeEntryValues), which takes no binding. The offset alone
	//~ decides: zero leaves the value where it is, and the Randomize toggles the card keeps beside the offsets are
	//~ editor-only data that a cook drops. A play keeps the amounts it picked for the level, pitch and filters
	//~ (FSoundContainerPlay), so a value that a binding changes during the play moves by them again rather than by a
	//~ new pick (SoundContainer::ApplyRandomDeltas). SoundContainer::MakeBuiltInParameterStore turns a pair of them
	//~ into the store a GeneratorSource or a sound applies. A new container and its entries start with the built-in
	//~ types, so one a parameter or a Blueprint makes has them before any consumer conforms it.
	//~
	//~ Playback. PlaybackMode plays each wave once, or loops the whole wave until the sound is stopped.
	//~
	//~ Loading. Entries hold their waves softly, and LoadBehavior decides when they load: as a play picks one, or every
	//~ one of them with the container's parent, as an executor of an action's collection registers.
	//~ USubsonicSoundContainerDataStore does both and keeps a loaded wave resident while the executor that loaded it is
	//~ registered. It finds the containers by reflection, through SoundContainer::ForEachContainer, so any action
	//~ holding one is covered.
	//~
	//~ Bindings. An entry's wave and every value bind by path, e.g. "<Container>.SoundData[2].SoundWave" or
	//~ "<Container>.SoundData[2].EntryData.Volume"; an object parameter can drive the soft wave (see
	//~ BindingUtils::CopyCompatibleValue). Read a container through ResolveParameter, which overlays all of them on a
	//~ copy. A binding on the whole container supplies everything in it, the shared values included, so nothing under
	//~ it takes a binding of its own (SoundContainer::CanBindInContainer), and binding it removes the bindings inside
	//~ it, which would override it (SoundContainer::RemoveBindingsUnderBoundContainer). A binding on an entry's wave
	//~ alone holds the entry's values at their defaults, with no bindings of their own
	//~ (SoundContainer::ResetValuesOfBoundWaves), since the wave can then be any wave. While the container loops, an
	//~ entry's StopTime and DecayTime take no binding, as a loop never reaches its window's end
	//~ (SoundContainer::IsBindingLeftOutByLoop). The container and its playback data are BlueprintTypes, so a parameter
	//~ can hold a whole container.
	//~
	//~ Adopting it. An action holds an FSoundContainer member, conforms it under its rules as its editors change the
	//~ mode or the entries, picks with PickIndex on a copy of its shuffle
	//~ (USubsonicSoundContainerDataStore::FindOrAddShuffle), loads the pick through LoadWave, keeps the one it plays
	//~ with KeepWave, and reads the data types its rules name. Its module registers the type as a consumer
	//~ (SoundContainer::RegisterConsumer), naming the container's path and the rules, so the editor hosts the
	//~ container's card for it; the rules also say which entry values it applies, and a hook, where it has one, sends
	//~ an action's authored values to the sound it plays, so an audition hears a live edit. A consumer that cannot end
	//~ a wave at a point in it times its window's end with SoundContainer::TimeWindowEnd. Play Source and Play Sound
	//~ adopt it so.
	USTRUCT(MinimalAPI, BlueprintType)
	struct FSoundContainer
	{
		GENERATED_BODY()

		// Removes or empties what Mode does not play under Rules (see FSoundContainerMode::ConformEntries), then gives
		// the container and each entry left the data types Rules names, keeping data of those types.
		UE_INTERNAL UE_API void Conform(const FSoundContainerRules& Rules);

		// The entry data at Index as DataType, or null if there is no such entry or it holds another
		// type.
		template <typename DataType>
		const DataType* GetEntryData(int32 Index) const
		{
			return SoundData.IsValidIndex(Index) ? SoundData[Index].EntryData.GetPtr<DataType>() : nullptr;
		}

		template <typename DataType>
		DataType* GetMutableEntryData(int32 Index)
		{
			return SoundData.IsValidIndex(Index) ? SoundData[Index].EntryData.GetMutablePtr<DataType>() : nullptr;
		}

		// Whether Mode is a ModeType or one of its subtypes, so FSoundContainerMode_Selector matches every rule.
		template <typename ModeType>
		bool IsMode() const
		{
			return Mode.GetPtr<ModeType>() != nullptr;
		}

		// The index into SoundData of the entry a play uses, as Mode picks it; INDEX_NONE plays nothing, as does a container
		// without a mode.
		UE_INTERNAL UE_API int32 PickIndex(TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const;

		// Sets Mode, then conforms to it under Rules.
		UE_INTERNAL UE_API void SetMode(TInstancedStruct<FSoundContainerMode> NewMode, const FSoundContainerRules& Rules);

#if WITH_EDITOR
		// Warns about the entries Mode will not play under Rules, leaving to the play an entry whose wave IsWaveBound says a
		// binding can supply.
		UE_INTERNAL UE_API void IsDataValid(const FSoundContainerRules& Rules, TFunctionRef<bool(int32 EntryIndex)> IsWaveBound, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const;
#endif // WITH_EDITOR

		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Subsonic", meta = (NoBinding))
		ESubsonicSoundContainerLoadBehavior LoadBehavior = ESubsonicSoundContainerLoadBehavior::WithParent;

		// How each play picks a wave: Sound plays its one wave, and Random and Shuffle pick one of several.
		//~ Set it through SetMode, which conforms SoundData.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, NoClear, Category = "Subsonic", meta = (NoBinding, ExcludeBaseStruct))
		TInstancedStruct<FSoundContainerMode> Mode = TInstancedStruct<FSoundContainerMode>::Make<FSoundContainerMode_Sound>();

		// Plays each wave once, or loops it until the sound is stopped. A loop ignores Stop Time and Decay Time.
		//~ A loop plays the whole wave: an entry's StartTime and fade in apply to its first pass only. A MetaSound
		//~ plays as its graph does.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Subsonic", meta = (NoBinding))
		ESubsonicPlaybackMode PlaybackMode = ESubsonicPlaybackMode::OneShot;

		// The level, pitch and filter values every wave plays with.
		//~ Starts with the built-in playback values, so a container a parameter or a Blueprint makes has values for a
		//~ binding to drive before any consumer conforms it.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Subsonic", meta = (ExcludeBaseStruct))
		TInstancedStruct<FSoundContainerDataBase> ContainerData = TInstancedStruct<FSoundContainerDataBase>::Make<FSoundContainerPlaybackData>();

		// The waves to play. Sound mode keeps exactly one.
		//~ Sound mode: always one entry, which conforming adds and editors empty rather than remove, so a binding on it
		//~ keeps an entry to drive. A selector: the entries it picks among. Bindings name entries by index, so editors
		//~ keep the order fixed and remove an entry only through a path that moves its successors' bindings.
		UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Subsonic", meta = (EditFixedOrder))
		TArray<FSoundContainerEntry> SoundData;
	};

	namespace SoundContainer
	{
		// A key of the wave Entry names, the same for every entry that names it, which FSoundContainerShuffle follows.
		UE_INTERNAL UE_API uint32 GetWaveKey(const FSoundContainerEntry& Entry);

		// When the window of an entry ends its wave, for a consumer that times the end itself: in wall seconds from now,
		// while the wave plays at PitchRatio and is at Position along it, when the fade out begins and how long it lasts.
		struct FWindowEndTiming
		{
			float FadeDelaySeconds = 0.0f;
			float FadeSeconds = 0.0f;

			// The level the fade out begins from: below one when it would have begun before the position it was timed from,
			// which the window's fade out has already lowered.
			float FadeFromLevel = 1.0f;
		};

		// The FWindowEndTiming of Entry's window in a wave of WaveDuration seconds. The window ends at StopTime, or with the
		// wave at zero, and the fade out takes the DecayTime before it, both measured along the wave, as the generator
		// measures them, so the pitch scales them into wall time. A fade out that would have begun before Position begins
		// now, from the level it has reached there, and runs out the rest. Unset when the window ends with the wave and has
		// no fade out, as the wave plays to its own end.
		UE_INTERNAL UE_API TOptional<FWindowEndTiming> TimeWindowEnd(const FSoundContainerEntryPlaybackData& Entry, float WaveDuration, float Position, float PitchRatio);

		// The level an entry plays at: its decibels added to the container's.
		UE_INTERNAL UE_API float StackDecibels(float SharedDecibels, float EntryDecibels);

		// The pitch shift an entry plays at: its semitones added to the container's.
		UE_INTERNAL UE_API float StackSemitones(float SharedSemitones, float EntrySemitones);

		// The high-pass cutoff an entry plays at: the higher of the two, where a cutoff of zero or less is a bypass that
		// gives way to the other.
		UE_INTERNAL UE_API float StackHighpassCutoff(float SharedHertz, float EntryHertz);

		// The low-pass cutoff an entry plays at: the lower of the two, where a cutoff of zero or less is a bypass that gives
		// way to the other.
		UE_INTERNAL UE_API float StackLowpassCutoff(float SharedHertz, float EntryHertz);

		// The shared values one play uses: each value whose random offset is above zero (VolumeRandomOffset and its siblings)
		// moves by an amount picked uniformly within it, either way. A bypassed cutoff (zero or less) stays bypassed, and a
		// randomized one stays within 20 Hz to 20 kHz. OutDeltas, if set, takes the amounts picked for the level, pitch and
		// filters, so a value that changes during the play moves by them again (see ApplyRandomDeltas).
		UE_INTERNAL UE_API FSoundContainerPlaybackData RandomizeSharedValues(const FSoundContainerPlaybackData& Shared, FSoundContainerRandomDeltas* OutDeltas = nullptr);

		// The values one play of an entry uses, as RandomizeSharedValues picks the shared ones, over a wave WaveDuration
		// seconds long, played as PlaybackMode says. A time value that moves stays at zero or above, and the window keeps a
		// length within the wave: a moved StartTime stays before the window's end, and a moved StopTime after its start. A
		// StopTime of zero, which plays to the end, stays so. A loop plays the whole wave, so its StopTime neither moves nor
		// ends the window. OutDeltas, if set, takes the amounts picked for the level, pitch and filters, as for the shared
		// values; the times shape only the play's start, so none is kept for them.
		UE_INTERNAL UE_API FSoundContainerEntryPlaybackData RandomizeEntryValues(const FSoundContainerEntryPlaybackData& Entry, float WaveDuration, ESubsonicPlaybackMode PlaybackMode, FSoundContainerRandomDeltas* OutDeltas = nullptr);

		// The level, pitch and filters a play that picked Deltas plays, for values that changed since: each value with a random
		// offset above zero moves by its delta, held within the offset it has now, under RandomizeSharedValues' rules, with no
		// new pick. A value whose offset is now zero, as after a binding replaced the values holding it, plays as given, as do
		// the other values.
		UE_INTERNAL UE_API FSoundContainerPlaybackData ApplyRandomDeltas(const FSoundContainerPlaybackData& Shared, const FSoundContainerRandomDeltas& Deltas);
		UE_INTERNAL UE_API FSoundContainerEntryPlaybackData ApplyRandomDeltas(const FSoundContainerEntryPlaybackData& Entry, const FSoundContainerRandomDeltas& Deltas);

		// The level, pitch and filters of a container's shared values or of an entry's (see
		// FSoundContainerPlaybackData).
		enum class ELevels : uint8
		{
			None = 0,
			Volume = 1 << 0,
			PitchShift = 1 << 1,
			LowpassCutoff = 1 << 2,
			HighpassCutoff = 1 << 3,
			All = Volume | PitchShift | LowpassCutoff | HighpassCutoff
		};
		ENUM_CLASS_FLAGS(ELevels);

		// What a binding on Path sets of the container at ContainerPath, both action-relative binding paths, among the values a
		// sound takes while it plays: one level, of the shared values or of an entry's, or the levels of what holds them, the
		// shared values, an entry's values, an entry, the entries or the container. None for a window, fade or release value,
		// which shapes only a play's start or end, for a wave, which only the next play takes, and for a path outside the
		// container (see FindBoundLevels).
		struct FBoundLevels
		{
			enum class EHolder : uint8
			{
				None,
				Level,
				SharedValues,
				EntryValues,
				Entry,
				Entries,
				Container
			};

			EHolder Holder = EHolder::None;

			// The level of a Level binding, and all of them for a holder.
			ELevels Levels = ELevels::None;

			// Whether a Level binding is on the shared values rather than an entry's.
			bool bShared = false;

			// The entry of a Level binding on an entry's values, or of an EntryValues or Entry binding; INDEX_NONE otherwise.
			int32 EntryIndex = INDEX_NONE;

			// Whether the binding sets levels of the shared values, and of the entry at Index.
			UE_INTERNAL UE_API bool SetsShared() const;
			UE_INTERNAL UE_API bool SetsEntry(int32 Index) const;
		};
		UE_INTERNAL UE_API FBoundLevels FindBoundLevels(FName ContainerPath, FName Path);

		// What an observed binding of a sound container consumer sets in what plays, which the consumer packs into the key it
		// gives the binding (see Core::FSubsonicEventActionBase::ObservesBoundValue), so a change of the binding needs no
		// reading of its path: levels of its container, the store of a MetaSound's inputs, or a routing value such as the
		// attenuation.
		struct FLiveValueKey
		{
			enum class EValue : uint8
			{
				None,
				Levels,
				SourceParameters,
				Routing
			};

			EValue Value = EValue::None;
			FBoundLevels Levels;

			UE_INTERNAL UE_API uint32 Pack() const;
			UE_INTERNAL UE_API static FLiveValueKey Unpack(uint32 Key);
		};

		// Whether a binding on Path sets a value of the parameter store at StorePath: the store, its bag or a parameter.
		UE_INTERNAL UE_API bool IsInParameterStore(FName StorePath, FName Path);

		// Keeps of Store, the parameter store at StorePath in Action, only the parameters Changes set: a binding on a parameter,
		// or on a value inside one, sets that parameter, and one on the store or on its bag sets each parameter that has no
		// binding of its own, which sets it instead.
		UE_INTERNAL UE_API void KeepChangedParameters(const Core::FSubsonicEventActionBase& Action, FGeneratorSourceParameterStore& Store, FName StorePath, TConstArrayView<Core::FObservedBindingChange> Changes);

		// Levels a live update sends the sound of a generator source, each as the play moved it: the shared values
		// SharedLevels names, and a selector wave's own EntryLevels names, which stack with the shared ones. A level only
		// the entry moved stacks with the shared value the generator applies now, which a later Set Parameters can have
		// set, rather than the play's.
		struct FGeneratorLevels
		{
			ELevels SharedLevels = ELevels::None;
			ELevels EntryLevels = ELevels::None;

			float Volume = 0.0f;
			float PitchShift = 0.0f;
			float LowpassCutoff = 0.0f;
			float HighpassCutoff = 0.0f;

			float EntryVolume = 0.0f;
			float EntryPitchShift = 0.0f;
			float EntryLowpassCutoff = 0.0f;
			float EntryHighpassCutoff = 0.0f;

			// The levels of Play that moved, the shared ones in SharedLevels and its entry's in EntryLevels, as it plays
			// them, moved by its random amounts.
			UE_INTERNAL UE_API static FGeneratorLevels Make(const FSoundContainerPlay& Play, ELevels SharedLevels, ELevels EntryLevels);
		};

		// Brings the plays of an action in line with changed bindings on levels of its container (see FSoundContainerPlay). A
		// binding on a level reads its parameter. One on a holder of levels reads the container it now supplies, once, for
		// each level no binding nearer the level sets, and for the entry a play picked only while that entry still holds the
		// wave the play plays. Each value is read once, as the first play that needs it is updated.
		class FPlayLevelUpdater
		{
		public:
			// ResolveSounds resolves the action's container as InContext reads it.
			UE_INTERNAL UE_API FPlayLevelUpdater(const Core::FSubsonicEventActionBase& InAction, FName InContainerPath, const Core::FExecutorContext& InContext, TFunction<FSoundContainer()> InResolveSounds);
			UE_INTERNAL UE_API ~FPlayLevelUpdater();

			// Adds a change of a binding that sets Levels.
			UE_INTERNAL UE_API void Add(const Core::FObservedBindingChange& Change, const FBoundLevels& Levels);

			bool IsEmpty() const
			{
				return Changes.IsEmpty();
			}

			// Brings Play, which plays Wave, in line with the changes. Adds the levels that moved, the shared ones to OutShared
			// and its entry's to OutEntry.
			UE_INTERNAL UE_API void Update(FSoundContainerPlay& Play, const USoundBase& Wave, ELevels& OutShared, ELevels& OutEntry);

		private:
			struct FChange
			{
				FName ParameterName;
				FBoundLevels Levels;
				TOptional<float> Value;
				bool bHasRead = false;
			};

			const FSoundContainer& GetSounds();

			const Core::FSubsonicEventActionBase& Action;
			FName ContainerPath;
			const Core::FExecutorContext& Context;
			TFunction<FSoundContainer()> ResolveSounds;
			TUniquePtr<FSoundContainer> Sounds;
			TArray<FChange, TInlineAllocator<4>> Changes;
		};

		// A store holding each built-in parameter under its BuiltInParameters name: Volume, PitchShift and the cutoffs from
		// Shared, and the window, fades and release from Entry. Entry's own level, pitch and cutoffs are left for the
		// consumer to stack.
		UE_INTERNAL UE_API FGeneratorSourceParameterStore MakeBuiltInParameterStore(const FSoundContainerPlaybackData& Shared, const FSoundContainerEntryPlaybackData& Entry);

		// Calls Func for each container held in the value of Struct at Memory: in a member, in a nested UStruct or an
		// FInstancedStruct, or in an array of them.
		UE_INTERNAL UE_API void ForEachContainer(const UStruct& Struct, const void* Memory, TFunctionRef<void(const FSoundContainer&)> Func);

		// Adds the path of each wave held by a WithParent container in the enabled actions of Collection's effective
		// events, once each, to OutPaths. A disabled action never runs, so its waves are left out.
		UE_INTERNAL UE_API void GatherWavesToLoadWithParent(const Core::FSubsonicEventCollectionDefinition& Collection, TArray<FSoftObjectPath>& OutPaths);

		// Action-relative binding path of the entry at Index of the container at ContainerPath,
		// "<ContainerPath>.SoundData[Index]".
		UE_INTERNAL UE_API FName MakeEntryPropertyPath(FName ContainerPath, int32 Index);

		// Action-relative binding path of that entry's wave, "<ContainerPath>.SoundData[Index].SoundWave".
		UE_INTERNAL UE_API FName MakeWavePropertyPath(FName ContainerPath, int32 Index);

		// Makes ActionStruct's actions a consumer of the container Consumer names, replacing any registration of the type.
		// Consumer.Rules must outlive the registration.
		UE_INTERNAL UE_API void RegisterConsumer(const UScriptStruct& ActionStruct, const FSoundContainerConsumer& Consumer);
		UE_INTERNAL UE_API void UnregisterConsumer(const UScriptStruct& ActionStruct);

		// The registration of ActionStruct, or of the nearest type it derives from that has one; null when none has.
		UE_INTERNAL UE_API const FSoundContainerConsumer* FindConsumer(const UScriptStruct& ActionStruct);

#if WITH_EDITOR
		// Whether a binding of Action can supply the wave of the entry at EntryIndex of the container at ContainerPath: one on
		// the wave, the entry, the entries or the container, which validation leaves to the play.
		UE_INTERNAL UE_API bool IsEntryWaveBound(const Core::FSubsonicEventActionBase& Action, FName ContainerPath, int32 EntryIndex);

		// Drops Action's bindings that name an entry at NumEntries or past it of the container at ContainerPath, as after a mode
		// switch kept fewer entries or a clear emptied them: a binding names its entry by index, so it would come to drive
		// whichever entry next takes that index. Returns true after dropping any.
		UE_INTERNAL UE_API bool RemoveBindingsPastEntries(Core::FSubsonicEventActionBase& Action, FName ContainerPath, int32 NumEntries);

		// Whether Action binds the whole container at ContainerPath. The binding then supplies everything in it, the shared
		// values included, so nothing in it takes a binding of its own (see CanBindInContainer).
		UE_INTERNAL UE_API bool IsContainerBound(const Core::FSubsonicEventActionBase& Action, FName ContainerPath);

		// Whether Action may add a binding on PropertyPath, the container at ContainerPath or a path inside it: always while
		// the container is not bound, and then only on the container itself.
		UE_INTERNAL UE_API bool CanBindInContainer(const Core::FSubsonicEventActionBase& Action, FName ContainerPath, FName PropertyPath);

		// The paths of Action's bindings inside the container at ContainerPath: on its entries, its shared values or anything
		// else in it. Binding the whole container removes them.
		UE_INTERNAL UE_API TArray<FName> FindBindingsInContainer(const Core::FSubsonicEventActionBase& Action, FName ContainerPath);

		// Drops Action's bindings inside the container at ContainerPath while the whole container is bound, since its binding
		// supplies everything in it. Returns true after dropping any.
		UE_INTERNAL UE_API bool RemoveBindingsUnderBoundContainer(Core::FSubsonicEventActionBase& Action, FName ContainerPath);

		// Warns when Action binds the whole container at ContainerPath and still has bindings inside it, which override what
		// the container's binding supplies, as data saved before an edit removed them can hold.
		UE_INTERNAL UE_API void ValidateContainerBindings(const Core::FSubsonicEventActionBase& Action, FName ContainerPath, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext);

		// Whether the value at PropertyPath, in Sounds, the container at ContainerPath, takes no binding while Sounds loops:
		// an entry's StopTime or DecayTime, as a loop never reaches its window's end or fades out to it.
		UE_INTERNAL UE_API bool IsBindingLeftOutByLoop(const FSoundContainer& Sounds, FName ContainerPath, FName PropertyPath);

		// Drops Action's bindings that a loop leaves out (see IsBindingLeftOutByLoop) while Sounds, the container at
		// ContainerPath, loops. Returns true after dropping any.
		UE_INTERNAL UE_API bool RemoveBindingsLeftOutByLoop(Core::FSubsonicEventActionBase& Action, const FSoundContainer& Sounds, FName ContainerPath);

		// The paths of Action's bindings on the values of the entry at EntryIndex of the container at ContainerPath: on its
		// EntryData, or on a value inside it. Binding the entry's wave removes them.
		UE_INTERNAL UE_API TArray<FName> FindEntryValueBindings(const Core::FSubsonicEventActionBase& Action, FName ContainerPath, int32 EntryIndex);

		// Holds at their defaults, with no bindings, the values of every entry of Sounds, the container at ContainerPath, whose
		// wave a binding of Action's own supplies, since the wave can then be any wave, which the entry's window, fades and
		// levels were not authored for. Returns true after changing any.
		UE_INTERNAL UE_API bool ResetValuesOfBoundWaves(Core::FSubsonicEventActionBase& Action, FSoundContainer& Sounds, FName ContainerPath);
#endif // WITH_EDITOR
	} // namespace SoundContainer
} // namespace UE::Subsonic

#undef UE_API
