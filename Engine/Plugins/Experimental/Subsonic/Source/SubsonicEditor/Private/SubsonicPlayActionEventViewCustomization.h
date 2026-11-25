// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "SubsonicActionEventViewCustomization.h"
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
	struct FSoundContainerEntryPlaybackMetadata;
	struct FSubsonicEventAction_GeneratorSourcePlay;
}

// Helpers behind the Play Source card, over the action's sound container: its Sound or selector waves, and the playback
// values the container and each entry hold.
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

	// Value a drag to ArcPosition (0 at the start of the arc, 1 at its end) writes; a filter's bypass end
	// writes 0.
	float ArcPositionToKnobValue(const FKnobSpec& Spec, float ArcPosition);

	// Whether a pick or a drop may write Action's Sound mode sound: an editable row whose sound no binding drives.
	bool CanAcceptWave(const FSubsonicEventAction_GeneratorSourcePlay& Action, bool bIsReadOnly);

	// Value as the knob writes it: only Volume and Pitch may go below zero, and a time knob stops at its MaxValue,
	// the wave's length.
	float ClampKnobValue(const FKnobSpec& Spec, float Value);

	// Value as Entry's window allows it, after ClampKnobValue: Start stays WaveformLaneMinWindowSeconds short of Stop, or
	// of the wave's end while Stop plays to it, and a set Stop stays that far past Start, as a lane drag keeps them; with
	// no room for that below the knob's top, a set Stop plays to the end. Other knobs pass Value through.
	float ClampKnobToWindow(const FKnobSpec& Spec, const FSoundContainerEntryPlaybackMetadata& Entry, float Value);

	// The exact USoundWaves among Assets that Action's entries do not hold yet, in drop order and without repeats. Reads
	// only the class and path, so nothing loads.
	TArray<FAssetData> FindWavesToAdd(const FSubsonicEventAction_GeneratorSourcePlay& Action, TConstArrayView<FAssetData> Assets);

	// BypassText at the bypass end, else the value with the knob's units, even outside the knob's range.
	FText FormatKnobValue(const FKnobSpec& Spec, float Value);

	// The knob a card's bank shows for Knob, apart from the lanes: the shared value for a level knob, and in Sound mode
	// the one entry's for a time knob. Unset for a time knob in Selector mode, which each wave's lane holds.
	TOptional<FKnobTarget> GetBankKnobTarget(const FSubsonicEventAction_GeneratorSourcePlay& Action, EKnob Knob);

	// The plain waves a play of Action can use, which the card draws: the sound in Sound mode, the waves in Selector
	// mode, loaded if they are not yet. Empty entries and other classes are left out.
	TArray<const USoundWave*> GetCardWaves(const FSubsonicEventAction_GeneratorSourcePlay& Action);

	// The wave of Action's entry at Index, loaded if it is not yet, if it is a plain wave; null otherwise.
	const USoundWave* GetEntryWave(const FSubsonicEventAction_GeneratorSourcePlay& Action, int32 Index);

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
	float GetKnobTimeLimit(const FSubsonicEventAction_GeneratorSourcePlay& Action, int32 EntryIndex);

	// The knob a drag of Handle on the lane of the entry at EntryIndex edits: the shared Volume for the level in Sound
	// mode, the entry's own in Selector mode, and the entry's value for every other handle.
	FKnobTarget GetLaneHandleTarget(const FSubsonicEventAction_GeneratorSourcePlay& Action, EWaveformLaneHandle Handle, int32 EntryIndex);

	// Every selection rule a selector can use: the FSoundContainerMode_Selector subtypes not marked Abstract or Hidden,
	// sorted by display name, so a rule struct added anywhere is listed.
	TArray<const UScriptStruct*> GetSelectorRuleTypes();

	// Action-relative binding path (see BindingUtils::MakePathName) of the Sound mode sound, the first entry's wave.
	FName GetSoundPropertyPath();

	// Whether Action shows a card: in Selector mode, and in Sound mode while there is no sound, so one can be picked or
	// dropped, or it is a plain wave. Any other sound plays without one, its parameters set in the Inspector. Reads only
	// a loaded sound, so it can be evaluated per frame.
	bool HasCard(const FSubsonicEventAction_GeneratorSourcePlay& Action);

	// The parameter a binding drives the value at PropertyPath with: one on the path itself, else on the nearest
	// UStruct that holds it, such as its entry or the container, whose binding drives every value inside. The search
	// stops at the container, which Execute resolves itself. OutBoundPath is the path the binding is on. None while
	// neither is bound.
	FName FindBoundParameter(const FSubsonicEventAction_GeneratorSourcePlay& Action, FName PropertyPath, FName* OutBoundPath = nullptr);

	// Whether a binding drives the knob's value, on its path or one that holds it (see FindBoundParameter). Cheap enough to
	// evaluate per frame.
	bool IsKnobBound(const FSubsonicEventAction_GeneratorSourcePlay& Action, const FKnobTarget& Target);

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
	bool IsSoundBound(const FSubsonicEventAction_GeneratorSourcePlay& Action);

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

	// A number in the current culture's decimal format or with a point, optionally followed by the knob's units, or
	// the knob's BypassText. Unset for anything else.
	TOptional<float> ParseKnobValue(const FKnobSpec& Spec, const FText& Text);

	// The knob's value, or its default while the container or the entry holds no playback metadata.
	float ReadKnobValue(const FSoundContainer& Sounds, const FKnobTarget& Target);

	// What dropping Assets on Action's card or row does. In Sound mode, one wave or MetaSound replaces the sound, and
	// several assets add their waves, switching to Selector mode; a binding on the sound refuses both. In Selector mode,
	// the waves are added. None on a read-only row, and when no asset fits or the entries already hold every dropped wave.
	ESoundDrop ResolveSoundDrop(const FSubsonicEventAction_GeneratorSourcePlay& Action, TConstArrayView<FAssetData> Assets, bool bIsReadOnly);

	ESoundKind ResolveSoundKind(const USoundWave* Sound);

	// Stores Value in the knob's field, floored at zero for every field but Volume and PitchShift, as their ClampMin
	// metadata says. The container or the entry gets its playback metadata first if it holds none, and Sound mode's one
	// entry is made if there is none. Writes nothing for a time knob without an entry, or an entry index past the others.
	void WriteKnobValue(FSoundContainer& Sounds, const FKnobTarget& Target, float Value);
} // namespace UE::Subsonic::Editor::PlayActionCardModel

namespace UE::Subsonic::Editor
{
	// Event view for Play Source: a sound drop-down in the row (Sound, with a picker of plain waves and MetaSounds, or
	// Selector, with its rules), and while the action has a card (see PlayActionCardModel::HasCard), the body: the wave's
	// lane beside knobs for its playback values, or a row per selector wave, each opening to its own lane and knobs,
	// beside knobs for the shared values. Each knob and lane box offers a binding button (see SSubsonicPlayActionCard).
	// A drop on either follows PlayActionCardModel::ResolveSoundDrop.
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
