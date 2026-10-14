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
class SWidget;
class UScriptStruct;
class USoundWave;
struct FAssetData;

namespace UE::Subsonic
{
	struct FGeneratorSourceBaseParameters;
	struct FSubsonicEventAction_GeneratorSourcePlay;
}

// Helpers behind the Play Source card, over the action's Sound or selector waves and its base parameters.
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

		// An exact USoundWave, which plays with the base parameters the card edits.
		Wave,

		// Any USoundWave subclass: a MetaSound, which plays with parameters of its own and no card, or a class
		// the action does not play (a procedural wave, a source bus).
		Other
	};

	// One knob per FGeneratorSourceBaseParameters field.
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

	// Value a drag to ArcPosition (0 at the start of the arc, 1 at its end) writes; a filter's bypass end
	// writes 0.
	float ArcPositionToKnobValue(const FKnobSpec& Spec, float ArcPosition);

	// Whether a pick or a drop may write Action's Sound mode sound: an editable row whose sound no binding drives.
	bool CanAcceptWave(const FSubsonicEventAction_GeneratorSourcePlay& Action, bool bIsReadOnly);

	// Value as the knob writes it: only Volume and Pitch may go below zero, and a time knob stops at its MaxValue,
	// the wave's length.
	float ClampKnobValue(const FKnobSpec& Spec, float Value);

	// Value as Parameters' window allows it, after ClampKnobValue: Start stays WaveformLaneMinWindowSeconds short of
	// Stop, or of the wave's end while Stop plays to it, and a set Stop stays that far past Start, as a lane drag
	// keeps them; with no room for that below the knob's top, a set Stop plays to the end. Other knobs pass Value
	// through.
	float ClampKnobToWindow(const FKnobSpec& Spec, const FGeneratorSourceBaseParameters& Parameters, float Value);

	// The exact USoundWaves among Assets that Action's Sounds would not hold yet once in Selector mode, which keeps the
	// plain waves Sounds holds, in drop order and without repeats. Reads only the class and path, so nothing loads.
	TArray<FAssetData> FindWavesToAdd(const FSubsonicEventAction_GeneratorSourcePlay& Action, TConstArrayView<FAssetData> Assets);

	// BypassText at the bypass end, else the value with the knob's units, even outside the knob's range.
	FText FormatKnobValue(const FKnobSpec& Spec, float Value);

	// The plain waves a play of Action can use, which the card draws: the sound in Sound mode, the waves in Selector
	// mode. Empty entries and other classes are left out.
	TArray<const USoundWave*> GetCardWaves(const FSubsonicEventAction_GeneratorSourcePlay& Action);

	float GetKnobDefaultValue(EKnob Knob);

	// The knob a drag on that lane handle edits: Attack and Decay for the fades, Volume for the level, Start and Stop
	// for the window's bounds.
	EKnob GetKnobForLaneHandle(EWaveformLaneHandle Handle);

	// Action-relative binding path (see BindingUtils::MakePathName) of the knob's field, e.g. "Parameters.Volume".
	FName GetKnobPropertyPath(EKnob Knob);

	// TimeLimitSeconds is the top of the Start, Stop, Attack, Decay and Release arcs (see GetKnobTimeLimit);
	// the other knobs ignore it.
	FKnobSpec GetKnobSpec(EKnob Knob, float TimeLimitSeconds);

	// The longest time any time knob means anything for Action: the longest of its card waves (see GetCardWaves), or
	// 10 s while it has none.
	float GetKnobTimeLimit(const FSubsonicEventAction_GeneratorSourcePlay& Action);

	// Every selection rule a selector can use: the FGeneratorSourceSoundMode_Selector subtypes not marked Abstract or
	// Hidden, sorted by display name, so a rule struct added anywhere is listed.
	TArray<const UScriptStruct*> GetSelectorRuleTypes();

	// Action-relative binding path (see BindingUtils::MakePathName) of the Sound mode sound, the first entry of Sounds.
	FName GetSoundPropertyPath();

	// Whether Action shows a card: in Selector mode, and in Sound mode while there is no sound, so one can be picked or
	// dropped, or it is a plain wave. Any other sound plays without one, its parameters set in the Inspector.
	bool HasCard(const FSubsonicEventAction_GeneratorSourcePlay& Action);

	// Cheap enough to evaluate per frame.
	bool IsKnobBound(const FSubsonicEventAction_GeneratorSourcePlay& Action, EKnob Knob);

	// Whether Value is the knob's bypass value (see EKnobBypassEnd).
	bool IsKnobBypassed(const FKnobSpec& Spec, float Value);

	// Whether the knob's field differs from the struct default.
	bool IsKnobEdited(const FGeneratorSourceBaseParameters& Parameters, EKnob Knob);

	// Whether Asset is a sound that Sound mode plays: an exact USoundWave or a MetaSound. Reads only the class, so
	// nothing loads.
	bool IsPlayableSoundAsset(const FAssetData& Asset);

	// Whether Asset is an exact USoundWave. Reads only the class path, so nothing loads.
	bool IsWaveAsset(const FAssetData& Asset);

	// Cheap enough to evaluate per frame.
	bool IsSoundBound(const FSubsonicEventAction_GeneratorSourcePlay& Action);

	// Arc position that draws Value. A bypassed filter sits at its bypass end; any other value outside the
	// knob's range sits at the nearer end.
	float KnobValueToArcPosition(const FKnobSpec& Spec, float Value);

	// What a lane drag of Handle writes to its knob's field, the inverse of MakeLaneEnvelope: the level's linear gain as
	// decibels within the Volume knob's range, a window end at the wave's end (-1, as FWaveformLaneEnvelope has it)
	// as Stop's 0, "end", and anything else as the lane reports it.
	float LaneHandleValueToKnobValue(EWaveformLaneHandle Handle, float Value);

	// What the lane draws of Parameters: StartTime and StopTime as the window, Volume as the level, AttackTime
	// as the ramp from the window's start and DecayTime as the ramp up to its end. ReleaseTime is left out
	// because it applies on Stop, not at a place in the asset.
	FWaveformLaneEnvelope MakeLaneEnvelope(const FGeneratorSourceBaseParameters& Parameters);

	// A number in the current culture's decimal format or with a point, optionally followed by the knob's units, or
	// the knob's BypassText. Unset for anything else.
	TOptional<float> ParseKnobValue(const FKnobSpec& Spec, const FText& Text);

	float ReadKnobValue(const FGeneratorSourceBaseParameters& Parameters, EKnob Knob);

	// What dropping Assets on Action's card or row does. In Sound mode, one wave or MetaSound replaces the sound, and
	// several assets add their waves, switching to Selector mode; a binding on the sound refuses both. In Selector mode,
	// the waves are added. None on a read-only row, and when no asset fits or Sounds already holds every dropped wave.
	ESoundDrop ResolveSoundDrop(const FSubsonicEventAction_GeneratorSourcePlay& Action, TConstArrayView<FAssetData> Assets, bool bIsReadOnly);

	ESoundKind ResolveSoundKind(const USoundWave* Sound);

	// Stores Value, floored at zero for every field but Volume and PitchShift, as the fields' ClampMin metadata says.
	void WriteKnobValue(FGeneratorSourceBaseParameters& Parameters, EKnob Knob, float Value);
} // namespace UE::Subsonic::Editor::PlayActionCardModel

namespace UE::Subsonic::Editor
{
	// Event view for Play Source: a sound drop-down in the row (Sound, with a picker of plain waves and MetaSounds, or
	// Selector, with its rules), and while the action has a card (see PlayActionCardModel::HasCard), the wave's lane, or
	// a row per selector wave, beside a knob per base parameter in the body. A drop on either follows
	// PlayActionCardModel::ResolveSoundDrop.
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
