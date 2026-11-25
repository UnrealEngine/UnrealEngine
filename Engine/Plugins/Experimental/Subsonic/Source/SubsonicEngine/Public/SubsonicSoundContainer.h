// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPtr.h"

#include "SubsonicSoundContainer.generated.h"

class UScriptStruct;
class USoundWave;
struct FSoftObjectPath;

#define UE_API SUBSONICENGINE_API

namespace UE::Subsonic
{
	// When the waves of a sound container load (see FSoundContainer).
	UENUM()
	enum class ESubsonicSoundContainerLoadBehavior : uint8
	{
		// A play loads the wave it picks as it executes, unless the wave is loaded already, which can stall that play. The
		// wave then stays loaded while the executor that played it is registered.
		OnExecution UMETA(DisplayName = "Load on Execution"),

		// Every wave of the container loads with the collection: each executor of the collection requests them all as it
		// registers, without waiting for them, and lets them go as it unregisters. A wave a binding supplies at a play
		// loads as that play picks it, as no request can know it.
		WithCollection UMETA(DisplayName = "Load with Collection")
	};

	namespace Core
	{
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
	struct FSoundContainerMetadataBase
	{
		GENERATED_BODY()
	};

	// Values one entry of a container holds for its own wave. A consumer reads the subtype its rules name.
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden))
	struct FSoundContainerEntryMetadataBase
	{
		GENERATED_BODY()
	};

	// The built-in playback values (see BuiltInParameters) a container applies to every wave it plays.
	USTRUCT(MinimalAPI, DisplayName = "Playback")
	struct FSoundContainerPlaybackMetadata : public FSoundContainerMetadataBase
	{
		GENERATED_BODY()

		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Decibels", UIMin = "-60", UIMax = "6"))
		float Volume = 0.0f;

		// In semitones. Changes the playback rate along with the pitch, so an entry's window and fades, which are measured
		// along its wave, pass faster or slower with it.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (UIMin = "-24", UIMax = "24"))
		float PitchShift = 0.0f;

		// Zero bypasses the filter.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float LowpassCutoff = 0.0f;

		// Zero bypasses the filter.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float HighpassCutoff = 0.0f;
	};

	// The built-in playback values of one entry: where in its wave playback runs and how it fades, and level, pitch and
	// filter values that stack on the container's (see SoundContainer::StackDecibels and its siblings) wherever the
	// consumer stacks them.
	USTRUCT(MinimalAPI, DisplayName = "Playback")
	struct FSoundContainerEntryPlaybackMetadata : public FSoundContainerEntryMetadataBase
	{
		GENERATED_BODY()

		// Adds to the container's Volume.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Decibels", UIMin = "-60", UIMax = "6"))
		float Volume = 0.0f;

		// In semitones. Adds to the container's PitchShift.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (UIMin = "-24", UIMax = "24"))
		float PitchShift = 0.0f;

		// Zero bypasses this filter. Otherwise the lower of this and the container's cutoff applies.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float LowpassCutoff = 0.0f;

		// Zero bypasses this filter. Otherwise the higher of this and the container's cutoff applies.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float HighpassCutoff = 0.0f;

		// Where in the wave playback begins. Read at the onset, so a later write through Set Parameters has no effect.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float StartTime = 0.0f;

		// Where in the wave playback ends, or a loop goes back to StartTime. Zero plays to the end.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float StopTime = 0.0f;

		// Fade in from StartTime. Shapes only the onset, so a later write through Set Parameters has no effect.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float AttackTime = 0.0f;

		// Fade out up to StopTime, or the end of the wave, reached whether or not the sound is stopped. Zero plays the tail
		// at full level. A loop never fades.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float DecayTime = 0.0f;

		// Fade taken when the sound is stopped, unless the stop sets its own. Zero stops at once.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float ReleaseTime = 0.0f;
	};

	// One wave of a container, and the values it holds for that wave.
	USTRUCT(MinimalAPI)
	struct FSoundContainerEntry
	{
		GENERATED_BODY()

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TSoftObjectPtr<USoundWave> SoundWave;

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ExcludeBaseStruct))
		TInstancedStruct<FSoundContainerEntryMetadataBase> Metadata;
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

	// What a consumer of containers can play, and the metadata types it reads. A null member allows or changes nothing.
	struct FSoundContainerRules
	{
		// Whether the consumer plays Wave as the one entry of Sound mode.
		bool (*CanPlayAlone)(const USoundWave& Wave) = nullptr;

		// Whether the consumer plays Wave when a selector picks it.
		bool (*CanSelect)(const USoundWave& Wave) = nullptr;

		// The metadata types conforming gives the container and each entry it keeps (see FSoundContainer::Conform).
		const UScriptStruct* ContainerMetadataType = nullptr;
		const UScriptStruct* EntryMetadataType = nullptr;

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
		// or its mode. Returns whether it dropped any. Null for an action that holds none.
		bool (*RemoveStaleParameters)(Core::FSubsonicEventActionBase& Action) = nullptr;

		// Sends Action's authored values to the sound its name plays for Executor, as an audition hears a live edit of it.
		// Null for an action whose sound takes no live values.
		void (*PushAuditionValues)(const Core::FSubsonicExecutor& Executor, const Core::FSubsonicEventActionBase& Action) = nullptr;

		// Whether Action, as it is set now, applies ValueName, a member of FSoundContainerEntryPlaybackMetadata that Rules
		// apply: a loop, for one, never reaches the fade out to its window's end. Null applies every value Rules apply.
		bool (*AppliesEntryValue)(const Core::FSubsonicEventActionBase& Action, FName ValueName) = nullptr;

		// Whether Action, as it is set now, plays a wave before its entry's StartTime too, as a loop of the whole wave does on
		// its later passes. Null plays none of it.
		bool (*PlaysBeforeStart)(const Core::FSubsonicEventActionBase& Action) = nullptr;

		// Action-relative path of the action's ESubsonicPlaybackMode, which the card's lanes toggle in place of an Inspector
		// row. None for an action without one.
		FName PlaybackModePath;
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
	USTRUCT(MinimalAPI, DisplayName = "Sound")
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
	USTRUCT(MinimalAPI, DisplayName = "Random")
	struct FSoundContainerMode_Random : public FSoundContainerMode_Selector
	{
		GENERATED_BODY()

		UE_INTERNAL UE_API virtual int32 PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const override;
	};

	// Every entry once, in random order, then a new shuffle, which avoids starting with the wave that just played.
	USTRUCT(MinimalAPI, DisplayName = "Shuffle")
	struct FSoundContainerMode_Shuffle : public FSoundContainerMode_Selector
	{
		GENERATED_BODY()

		// A new pass never begins with the wave that played last unless every entry names it, so a wave plays twice in a
		// row only when two entries name it and play back to back within a pass, or when no other wave is there to play. A
		// pass follows the waves the entries name, as the play reads them with their bindings applied, so an edit or a
		// binding that moves or swaps them starts a new pass, which does not begin with the wave that just played either.
		UE_INTERNAL UE_API virtual int32 PickIndex(TConstArrayView<FSoundContainerEntry> Entries, TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const override;
	};

	/**
	 * The waves an action plays from, how a play picks one, when they load, and the values they play with.
	 *
	 * Picking. Mode picks the entry each play uses: Sound mode its one entry, a selection rule (Random, Shuffle) one of
	 * several. The modes are a hierarchy of their own and need no metadata. A consumer passes its FSoundContainerRules
	 * wherever what it can play matters: conforming the entries to the mode, and validating them.
	 *
	 * Values. ContainerMetadata holds what applies to every entry, and each entry's Metadata what applies to its own wave;
	 * the consumer's rules name the types it reads, and conforming sets them. FSoundContainerPlaybackMetadata and
	 * FSoundContainerEntryPlaybackMetadata carry the built-in playback values (see BuiltInParameters): level, pitch and
	 * filters for every entry; each entry's window, fades and release; and per-entry level, pitch and filters a consumer
	 * can stack on the shared ones (SoundContainer::StackDecibels and its siblings). SoundContainer::MakeBuiltInParameterStore
	 * turns a pair of them into the store a GeneratorSource or a sound applies.
	 *
	 * Loading. Entries hold their waves softly, and LoadBehavior decides when they load: as a play picks one, or every one
	 * of them as an executor of the collection registers. USubsonicSoundContainerDataStore does both and keeps a loaded wave
	 * resident while the executor that loaded it is registered. It finds the containers by reflection, through
	 * SoundContainer::ForEachContainer, so any action holding one is covered.
	 *
	 * Bindings. An entry's wave and every value bind by path, e.g. "<Container>.SoundData[2].SoundWave" or
	 * "<Container>.SoundData[2].Metadata.Volume"; an object parameter can drive the soft wave (see
	 * BindingUtils::CopyCompatibleValue). Read a container through ResolveParameter, which overlays all of them on a copy.
	 *
	 * Adopting it. An action holds an FSoundContainer member, conforms it under its rules as its editors change the mode or
	 * the entries, picks with PickIndex on a copy of its shuffle (USubsonicSoundContainerDataStore::FindOrAddShuffle), loads
	 * the pick through LoadWave, keeps the one it plays with KeepWave, and reads the metadata types its rules name. Its
	 * module registers the type as a consumer (SoundContainer::RegisterConsumer), naming the container's path and the
	 * rules, so the editor hosts the container's card for it; the rules also say which entry values it applies, and a
	 * hook, where it has one, sends an action's authored values to the sound it plays, so an audition hears a live edit.
	 * A consumer that cannot end a wave at a point in it times its window's end with SoundContainer::TimeWindowEnd. Play
	 * Source and Play Sound adopt it so.
	 */
	USTRUCT(MinimalAPI)
	struct FSoundContainer
	{
		GENERATED_BODY()

		// Removes or empties what Mode does not play under Rules (see FSoundContainerMode::ConformEntries), then gives the
		// container and each entry left the metadata types Rules names, keeping metadata already of those types.
		UE_INTERNAL UE_API void Conform(const FSoundContainerRules& Rules);

		// The entry metadata at Index as MetadataType, or null if there is no such entry or it holds another type.
		template <typename MetadataType>
		const MetadataType* GetEntryMetadata(int32 Index) const
		{
			return SoundData.IsValidIndex(Index) ? SoundData[Index].Metadata.GetPtr<MetadataType>() : nullptr;
		}

		template <typename MetadataType>
		MetadataType* GetMutableEntryMetadata(int32 Index)
		{
			return SoundData.IsValidIndex(Index) ? SoundData[Index].Metadata.GetMutablePtr<MetadataType>() : nullptr;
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

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicSoundContainerLoadBehavior LoadBehavior = ESubsonicSoundContainerLoadBehavior::WithCollection;

		// Set it through SetMode, which conforms SoundData.
		UPROPERTY(EditAnywhere, NoClear, Category = "Subsonic", meta = (NoBinding, ExcludeBaseStruct))
		TInstancedStruct<FSoundContainerMode> Mode = TInstancedStruct<FSoundContainerMode>::Make<FSoundContainerMode_Sound>();

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ExcludeBaseStruct))
		TInstancedStruct<FSoundContainerMetadataBase> ContainerMetadata;

		// Sound mode: always one entry, which conforming adds and editors empty rather than remove, so a binding on it
		// keeps an entry to drive. A selector: the entries it picks among. Bindings name entries by index, so editors keep
		// the order fixed and remove an entry only through a path that moves its successors' bindings.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (EditFixedOrder))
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
		UE_INTERNAL UE_API TOptional<FWindowEndTiming> TimeWindowEnd(const FSoundContainerEntryPlaybackMetadata& Entry, float WaveDuration, float Position, float PitchRatio);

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

		// A store holding each built-in parameter under its BuiltInParameters name: Volume, PitchShift and the cutoffs from
		// Shared, and the window, fades and release from Entry. Entry's own level, pitch and cutoffs are left for the
		// consumer to stack.
		UE_INTERNAL UE_API FGeneratorSourceParameterStore MakeBuiltInParameterStore(const FSoundContainerPlaybackMetadata& Shared, const FSoundContainerEntryPlaybackMetadata& Entry);

		// Calls Func for each container held in the value of Struct at Memory: in a member, in a nested UStruct or an
		// FInstancedStruct, or in an array of them.
		UE_INTERNAL UE_API void ForEachContainer(const UStruct& Struct, const void* Memory, TFunctionRef<void(const FSoundContainer&)> Func);

		// Adds the path of each wave held by a WithCollection container in the enabled actions of Collection's effective
		// events, once each, to OutPaths. A disabled action never runs, so its waves are left out.
		UE_INTERNAL UE_API void GatherWavesToLoadWithCollection(const Core::FSubsonicEventCollectionDefinition& Collection, TArray<FSoftObjectPath>& OutPaths);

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
#endif // WITH_EDITOR
	} // namespace SoundContainer
} // namespace UE::Subsonic

#undef UE_API
