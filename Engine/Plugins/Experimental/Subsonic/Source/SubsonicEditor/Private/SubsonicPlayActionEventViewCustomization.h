// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "SubsonicActionEventViewCustomization.h"
#include "SubsonicPlayModes.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "WaveformLaneData.h"
#include "Widgets/Views/STableRow.h"

class FDragDropEvent;
class FProperty;
class SWidget;
class UScriptStruct;
class USoundWave;
struct FAssetData;

namespace UE::Subsonic
{
	struct FSoundContainer;
	struct FSoundContainerConsumer;
	struct FSoundContainerEntryPlaybackMetadata;
	struct FSubsonicEventAction_GeneratorSourcePlay;
}

// Helpers behind the sound container card, Play Source's and Play Sound's, over the action's sound container
// (see FCardAction): its Sound or selector waves, and the playback values the container and each entry hold.
namespace UE::Subsonic::Editor::PlayActionCardModel
{
	// What a drop of assets on the card or its row does.
	enum class ESoundDrop : uint8
	{
		None,

		// Replaces Context's Sound.
		SetSound,

		// Adds waves to the selector, switching to Selector mode.
		AddWaves
	};

	// What the card presents for the action's Sound, decided by its class alone.
	enum class ESoundKind : uint8
	{
		None,

		// An exact USoundWave, which plays with the playback values the card edits.
		Wave,

		// Any USoundWave subclass: a MetaSound, which plays with parameters of its own and no card, or a class
		// the action does not play (a procedural wave, a source bus).
		Other
	};

	// One knob per built-in playback value (see FSoundContainerPlaybackMetadata and FSoundContainerEntryPlaybackMetadata).
	enum class EKnob : uint8
	{
		Volume,
		Pitch,
		LowPass,
		HighPass,
		Attack,
		Decay,
		Release,
		Start,
		Stop
	};

	// How a knob's arc position maps to its value.
	enum class EKnobScale : uint8
	{
		Linear,

		// Linear in amplitude between the decibel limits, so unity gain sits mid-arc on a -60 .. +6 dB knob.
		Decibels,

		// Logarithmic in frequency.
		Frequency
	};

	// The end of a knob's arc that stores 0, where 0 turns the parameter off: a filter's bypass, or Stop's
	// "play to the end".
	enum class EKnobBypassEnd : uint8
	{
		None,
		Min,
		Max
	};

	struct FKnobSpec
	{
		EKnob Knob = EKnob::Volume;
		FText Caption;
		FText Tooltip;
		FText Units;
		EKnobScale Scale = EKnobScale::Linear;

		// The arc's range. The field may hold values outside it, from the Details panel, or from the readout on
		// all but the time knobs.
		float MinValue = 0.0f;
		float MaxValue = 1.0f;

		EKnobBypassEnd BypassEnd = EKnobBypassEnd::None;

		// The readout at the bypass end: "off" for a filter, "end" for Stop.
		FText BypassText;
	};

	// The value a knob edits: which one (Knob), and whose (EntryIndex). INDEX_NONE is the container's shared playback
	// values, which hold Volume, Pitch and the filters. An index names an entry, which holds the time values and, in
	// Selector mode, Volume, Pitch and filters of its own that stack on the shared ones.
	struct FKnobTarget
	{
		EKnob Knob = EKnob::Volume;
		int32 EntryIndex = INDEX_NONE;
	};

	// What a card shows: an action and its type, the sound container it plays from, and where that container is and what
	// the action plays from it (see SoundContainer::FindConsumer). A Play Source converts to one, so the model reads it
	// directly.
	struct FCardAction
	{
		FCardAction(const FSubsonicEventAction_GeneratorSourcePlay& InPlay);
		FCardAction(const Core::FSubsonicEventActionBase& InAction, const UScriptStruct& InActionStruct, const FSoundContainer& InSounds, const FSoundContainerConsumer& InConsumer);

		const Core::FSubsonicEventActionBase& Action;
		const UScriptStruct& ActionStruct;
		const FSoundContainer& Sounds;
		const FSoundContainerConsumer& Consumer;
	};

	// The card action of Action, of the type ActionStruct, when that type plays from a sound container it holds; unset
	// otherwise.
	TOptional<FCardAction> FindCardAction(const Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct);

	// The card action of the context's action, resolved as FActionEventViewContext::FindAction resolves it.
	TOptional<FCardAction> FindCardAction(const FActionEventViewContext& Context);

	// The sound container of Action, of the type ActionStruct, for an edit to write, and the consumer it plays under; null
	// when that type plays from none.
	FSoundContainer* FindMutableCardSounds(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, const FSoundContainerConsumer*& OutConsumer);

	// Value a drag to ArcPosition (0 at the start of the arc, 1 at its end) writes; a filter's bypass end
	// writes 0.
	float ArcPositionToKnobValue(const FKnobSpec& Spec, float ArcPosition);

	// Whether a selector of Action picks Wave, under the action's rules.
	bool CanSelectWave(const FCardAction& Action, const USoundWave& Wave);

	// Whether a pick or a drop may write Action's Sound mode sound: an editable row whose sound no binding drives.
	bool CanAcceptWave(const FCardAction& Action, bool bIsReadOnly);

	// Value as the knob writes it: only Volume and Pitch may go below zero, and a time knob stops at its MaxValue,
	// the wave's length.
	float ClampKnobValue(const FKnobSpec& Spec, float Value);

	// Value as Entry's window allows it, after ClampKnobValue, so the window and its fades stay within the wave. The window
	// runs from Start to Stop, or to the wave's end while Stop plays to it, and holds the fade in and the fade out end to
	// end, and WaveformLaneMinWindowSeconds at least: Start stays that far short of the window's end, a set Stop that far
	// past Start, and each fade within what the other leaves of the window. With no room for that below the knob's top, a
	// set Stop plays to the end. Other knobs pass Value through. Weigh an edit against GetEditableEntryTimes, not the
	// stored values, so a bound value holds none back.
	float ClampKnobToWindow(const FKnobSpec& Spec, const FSoundContainerEntryPlaybackMetadata& Entry, float Value);

	// The time values of the entry at EntryIndex as an edit of one of them weighs them (see ClampKnobToWindow): a value a
	// binding drives, or one the action leaves out, as a loop leaves out its window's end, counts as none, so it neither
	// holds the others back nor is held back by them. A stored Stop that counts as none plays to the wave's end.
	FSoundContainerEntryPlaybackMetadata GetEditableEntryTimes(const FCardAction& Action, int32 EntryIndex);

	// The exact USoundWaves among Assets that Action's entries do not hold yet, in drop order and without repeats. Reads
	// only the class and path, so nothing loads.
	TArray<FAssetData> FindWavesToAdd(const FCardAction& Action, TConstArrayView<FAssetData> Assets);

	// BypassText at the bypass end, else the value with the knob's units, even outside the knob's range.
	FText FormatKnobValue(const FKnobSpec& Spec, float Value);

	// The knob a card's bank shows for Knob, apart from the lanes: the shared value for a level knob, and in Sound mode
	// the one entry's for a time knob. Unset for a time knob in Selector mode, which each wave's lane holds, and for a knob
	// whose value the action's rules never apply (see IsKnobAppliedByRules).
	TOptional<FKnobTarget> GetBankKnobTarget(const FCardAction& Action, EKnob Knob);

	// The plain waves a play of Action can use, which the card draws: the sound in Sound mode, the waves in Selector
	// mode, loaded if they are not yet. Empty entries and other classes are left out.
	TArray<const USoundWave*> GetCardWaves(const FCardAction& Action);

	// The wave of Action's entry at Index, loaded if it is not yet, if it is a plain wave; null otherwise.
	const USoundWave* GetEntryWave(const FCardAction& Action, int32 Index);

	float GetKnobDefaultValue(EKnob Knob);

	// The knob a drag on that lane handle edits: Attack and Decay for the fades, Volume for the level, Start and Stop
	// for the window's bounds.
	EKnob GetKnobForLaneHandle(EWaveformLaneHandle Handle);

	// Binding path of the knob's value within the container at ContainerPath, e.g. "<ContainerPath>.ContainerMetadata.Volume"
	// or "<ContainerPath>.SoundData[2].Metadata.AttackTime".
	FName GetKnobPropertyPath(FName ContainerPath, const FKnobTarget& Target);

	// Action-relative binding path (see BindingUtils::MakePathName) of the knob's value on a Play Source, whose container
	// is "Context.Sounds".
	FName GetKnobPropertyPath(const FKnobTarget& Target);

	// The property the knob's value is, in FSoundContainerPlaybackMetadata for a shared value or in
	// FSoundContainerEntryPlaybackMetadata for an entry's, which decides the parameters that can drive it. Null for a time
	// knob without an entry.
	const FProperty* GetKnobProperty(const FKnobTarget& Target);

	// TimeLimitSeconds is the top of the Start, Stop, Attack, Decay and Release arcs (see GetKnobTimeLimit); the other
	// knobs ignore it. bStacked words a level knob's tooltip for an entry's own value, which stacks on the shared one.
	FKnobSpec GetKnobSpec(EKnob Knob, float TimeLimitSeconds, bool bStacked = false);

	// The longest time a time knob of the entry at EntryIndex means anything: its wave's length. INDEX_NONE takes the
	// longest of Action's card waves (see GetCardWaves). 10 s without a wave.
	float GetKnobTimeLimit(const FCardAction& Action, int32 EntryIndex);

	// The knob a drag of Handle on the lane of the entry at EntryIndex edits: the shared Volume for the level in Sound
	// mode, the entry's own in Selector mode, and the entry's value for every other handle.
	FKnobTarget GetLaneHandleTarget(const FCardAction& Action, EWaveformLaneHandle Handle, int32 EntryIndex);

	// Every selection rule a selector can use: the FSoundContainerMode_Selector subtypes not marked Abstract or Hidden,
	// sorted by display name, so a rule struct added anywhere is listed.
	TArray<const UScriptStruct*> GetSelectorRuleTypes();

	// Action-relative binding path (see BindingUtils::MakePathName) of a Play Source's Sound mode sound, the first entry's wave.
	FName GetSoundPropertyPath();

	// Action-relative binding path of the action's Sound mode sound, the first entry's wave of its container.
	FName GetSoundPropertyPath(const FCardAction& Action);

	// The sound Sound mode plays: the first entry's wave, loaded if it is not yet. Null in Selector mode.
	USoundWave* LoadSound(const FCardAction& Action);

	// Whether Action shows a card: in Selector mode, and in Sound mode while there is no sound, so one can be picked or
	// dropped, or it is a plain wave. Any other sound plays without one, its parameters set in the Inspector. Reads only
	// a loaded sound, so it can be evaluated per frame.
	bool HasCard(const FCardAction& Action);

	// Whether the card has a lane, and with it the Loop toggle (see GetPlaybackMode): Sound mode's plain wave, or a selector
	// entry's, once loaded, as the card loads them to draw them. Never loads a wave, as the Inspector asks every frame.
	bool HasLane(const FCardAction& Action);

	// The parameter a binding drives the value at PropertyPath with: one on the path itself, else on the nearest
	// UStruct that holds it, such as its entry or the container, whose binding drives every value inside. The search
	// stops at the container, which Execute resolves itself. OutBoundPath is the path the binding is on. None while
	// neither is bound.
	FName FindBoundParameter(const FCardAction& Action, FName PropertyPath, FName* OutBoundPath = nullptr);

	// Whether a binding drives the knob's value, on its path or one that holds it (see FindBoundParameter). Cheap enough to
	// evaluate per frame.
	bool IsKnobBound(const FCardAction& Action, const FKnobTarget& Target);

	// Whether the action's rules apply the knob's value: every one but Stop for a consumer that does not end a wave at its
	// window, Decay for one that does not fade it out and Release for one that does not release it (see
	// FSoundContainerRules). A card leaves out a knob its rules never apply.
	bool IsKnobAppliedByRules(const FCardAction& Action, EKnob Knob);

	// Whether the action, as it is set now, applies the knob's value: its rules apply it, and its settings do not leave it
	// out, as a loop leaves out a fade out to its window's end (see FSoundContainerConsumer::AppliesEntryValue). A card
	// grays out a knob its rules apply but its settings leave out.
	bool IsKnobApplied(const FCardAction& Action, EKnob Knob);

	// The playback mode the action's lanes toggle (see FSoundContainerConsumer::PlaybackModePath): unset for an action
	// without one, or while the action hides it, as a MetaSound plays as its graph does.
	TOptional<ESubsonicPlaybackMode> GetPlaybackMode(const FCardAction& Action);

	// Writes Mode to the playback mode of Action, of the type ActionStruct, for an edit to make. False for an action
	// without one.
	bool WritePlaybackMode(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, ESubsonicPlaybackMode Mode);

	// Whether Value is the knob's bypass value (see EKnobBypassEnd).
	bool IsKnobBypassed(const FKnobSpec& Spec, float Value);

	// Whether the knob's value differs from its default.
	bool IsKnobEdited(const FSoundContainer& Sounds, const FKnobTarget& Target);

	// Whether Asset is a sound that Sound mode plays: an exact USoundWave or a MetaSound. Reads only the class, so
	// nothing loads.
	bool IsPlayableSoundAsset(const FAssetData& Asset);

	// Whether Asset is an exact USoundWave. Reads only the class path, so nothing loads.
	bool IsWaveAsset(const FAssetData& Asset);

	// Whether a binding drives the Sound mode sound, on its path or one that holds it (see FindBoundParameter). Cheap
	// enough to evaluate per frame.
	bool IsSoundBound(const FCardAction& Action);

	// Whether Knob is a time value: Start, Stop, Attack, Decay or Release, which belong to an entry's wave.
	bool IsTimeKnob(EKnob Knob);

	// Arc position that draws Value. A bypassed filter sits at its bypass end; any other value outside the
	// knob's range sits at the nearer end.
	float KnobValueToArcPosition(const FKnobSpec& Spec, float Value);

	// What a lane drag of Handle writes to its knob, the inverse of MakeLaneEnvelope: the level's linear gain as decibels,
	// less LevelOffsetDecibels (the shared Volume an entry's own stacks on), within the Volume knob's range, whose top
	// rises to LevelAtPressDecibels, the value as the drag began, so a level typed in above the range drags down from where
	// it is rather than jump; a window end at the wave's end (-1, as FWaveformLaneEnvelope has it) as Stop's 0, "end"; and
	// anything else as the lane reports it.
	float LaneHandleValueToKnobValue(EWaveformLaneHandle Handle, float Value, float LevelOffsetDecibels = 0.0f, float LevelAtPressDecibels = TNumericLimits<float>::Lowest());

	// What the lane of the entry at EntryIndex draws of Sounds: the entry's StartTime and StopTime as the window, its
	// AttackTime as the ramp from the window's start and DecayTime as the ramp up to its end, and the shared Volume as the
	// level, with the entry's own added while bStacked. ReleaseTime is left out because it applies on Stop, not at a place
	// in the asset.
	FWaveformLaneEnvelope MakeLaneEnvelope(const FSoundContainer& Sounds, int32 EntryIndex, bool bStacked);

	// The lane of the entry at EntryIndex as the action plays it: MakeLaneEnvelope, stacked in Selector mode, without a
	// window end or a fade out the action does not apply, and with the wave before the start playing when the action plays
	// it there too (see FSoundContainerConsumer::PlaysBeforeStart).
	FWaveformLaneEnvelope MakeCardLaneEnvelope(const FCardAction& Action, int32 EntryIndex);

	// A number in the current culture's decimal format or with a point, optionally followed by the knob's units, or
	// the knob's BypassText. Unset for anything else.
	TOptional<float> ParseKnobValue(const FKnobSpec& Spec, const FText& Text);

	// The knob's value, or its default while the container or the entry holds no playback metadata.
	float ReadKnobValue(const FSoundContainer& Sounds, const FKnobTarget& Target);

	// What dropping Assets on Action's card or row does. In Sound mode, one wave or MetaSound replaces the sound, and
	// several assets add their waves, switching to Selector mode; a binding on the sound refuses both. In Selector mode,
	// the waves are added. None on a read-only row, and when no asset fits or the entries already hold every dropped wave.
	ESoundDrop ResolveSoundDrop(const FCardAction& Action, TConstArrayView<FAssetData> Assets, bool bIsReadOnly);

	// The asset among Assets that a drop on the selector row of the entry at EntryIndex puts in place of the entry's wave:
	// the first exact USoundWave, read from its class alone, as a dragged asset need not be loaded. Null in any other mode,
	// on a read-only row, past the entries, or while a binding drives the entry's wave. A drop anywhere else on the card
	// adds waves (see ResolveSoundDrop).
	const FAssetData* FindReplacementWave(const FCardAction& Action, int32 EntryIndex, TConstArrayView<FAssetData> Assets, bool bIsReadOnly);

	ESoundKind ResolveSoundKind(const USoundWave* Sound);

	// Whether Play Source plays Sound: an exact Sound Wave or a MetaSound. Null, which clears the sound, passes.
	bool CanPlaySound(const USoundWave* Sound);

	// Makes Sound the one sound of Action, of the type ActionStruct, in Sound mode, keeping the first entry's playback
	// values, scaled to a new wave's length, then drops parameters its sound no longer offers. Does nothing for an action
	// without a sound container.
	void ApplySound(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct, USoundWave* Sound);

	// Conforms the sounds of Action, of the type ActionStruct, to their rules and drops parameters its sound no longer offers.
	void ConformSounds(Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct);

	// Stores Value in the knob's field, floored at zero for every field but Volume and PitchShift, as their ClampMin
	// metadata says. The container or the entry gets its playback metadata first if it holds none, and Sound mode's one
	// entry is made if there is none. Writes nothing for a time knob without an entry, or an entry index past the others.
	void WriteKnobValue(FSoundContainer& Sounds, const FKnobTarget& Target, float Value);

	// Scales the time values of the entry at EntryIndex, its window, fades and release, by NewSeconds / OldSeconds, as a
	// wave of another length takes the entry's place, so each keeps its place in the wave: a 0.5 s fade in on a 1 s wave
	// becomes 0.25 s on a 0.5 s one. A value a binding drives keeps its own (see IsKnobBound), and nothing changes unless
	// both lengths are known. Action is the card action of Sounds.
	void ScaleEntryTimeValues(const FCardAction& Action, FSoundContainer& Sounds, int32 EntryIndex, float OldSeconds, float NewSeconds);
} // namespace UE::Subsonic::Editor::PlayActionCardModel

namespace UE::Subsonic::Editor
{
	// Event view for an action that plays from a sound container, Play Source and Play Sound: a sound drop-down in
	// the row (Sound, with a picker of plain waves and MetaSounds, or Selector, with its rules), and while the action has a
	// card (see PlayActionCardModel::HasCard), the body: the wave's lane beside knobs for its playback values, or a row per
	// selector wave, each opening to its own lane and knobs, beside knobs for the shared values. Each knob and lane box
	// offers a binding button (see SSubsonicPlayActionCard). A drop on either follows PlayActionCardModel::ResolveSoundDrop.
	class FPlayActionEventViewCustomization : public ISubsonicActionEventViewCustomization
	{
	public:
		static TSharedRef<ISubsonicActionEventViewCustomization> MakeInstance();

		// ISubsonicActionEventViewCustomization
		virtual FReply AcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context) override;
		virtual TSharedRef<SWidget> BuildBody(const FActionEventViewContext& Context) override;
		virtual TSharedRef<SWidget> BuildCollapsedSummary(const FActionEventViewContext& Context) override;
		virtual TSharedRef<SWidget> BuildRowExtension(const FActionEventViewContext& Context) override;
		virtual TOptional<EItemDropZone> CanAcceptRowDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context) const override;
		virtual bool HasBody(const FActionEventViewContext& Context) const override;
	};
} // namespace UE::Subsonic::Editor
