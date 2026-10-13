// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "SubsonicActionEventViewCustomization.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "WaveformLaneData.h"
#include "Widgets/Views/STableRow.h"

class FDragDropEvent;
class SWidget;
class USoundWave;
struct FAssetData;

namespace UE::Subsonic
{
	struct FGeneratorSourceBaseParameters;
	struct FSubsonicEventAction_GeneratorSourcePlay;
}

// Helpers behind the Play Source card, over the action's single Sound and its base parameters.
namespace UE::Subsonic::Editor::PlayActionCardModel
{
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

	// Whether a pick or a wave drop may write Action's Sound: an editable row whose Sound no binding drives.
	// A refused drop falls through to the row.
	bool CanAcceptWave(const FSubsonicEventAction_GeneratorSourcePlay& Action, bool bIsReadOnly);

	// Value as the knob writes it: only Volume and Pitch may go below zero, and a time knob stops at its MaxValue,
	// the wave's length.
	float ClampKnobValue(const FKnobSpec& Spec, float Value);

	// Value as Parameters' window allows it, after ClampKnobValue: Start stays WaveformLaneMinWindowSeconds short of
	// Stop, or of the wave's end while Stop plays to it, and a set Stop stays that far past Start, as a lane drag
	// keeps them. Other knobs pass Value through.
	float ClampKnobToWindow(const FKnobSpec& Spec, const FGeneratorSourceBaseParameters& Parameters, float Value);

	// BypassText at the bypass end, else the value with the knob's units, even outside the knob's range.
	FText FormatKnobValue(const FKnobSpec& Spec, float Value);

	float GetKnobDefaultValue(EKnob Knob);

	// The knob a drag on that lane handle edits: Attack and Decay for the fades, Volume for the level, Start and Stop
	// for the window's bounds.
	EKnob GetKnobForLaneHandle(EWaveformLaneHandle Handle);

	// Action-relative binding path (see BindingUtils::MakePathName) of the knob's field, e.g. "Parameters.Volume".
	FName GetKnobPropertyPath(EKnob Knob);

	// TimeLimitSeconds is the top of the Start, Stop, Attack, Decay and Release arcs (see GetKnobTimeLimit);
	// the other knobs ignore it.
	FKnobSpec GetKnobSpec(EKnob Knob, float TimeLimitSeconds);

	// The longest time any time knob means anything for Sound: its duration, or 10 s while it is not a plain wave.
	float GetKnobTimeLimit(const USoundWave* Sound);

	// Action-relative binding path (see BindingUtils::MakePathName) of the Sound.
	FName GetSoundPropertyPath();

	// Whether the card shows for Action: in Sound mode while there is no Sound, so a wave can be picked or dropped, and
	// for a plain wave. Any other Sound plays without one, its parameters set in the Inspector, and a selector's waves
	// are edited there too.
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

	ESoundKind ResolveSoundKind(const USoundWave* Sound);

	// Stores Value, floored at zero for every field but Volume and PitchShift, as the fields' ClampMin metadata says.
	void WriteKnobValue(FGeneratorSourceBaseParameters& Parameters, EKnob Knob, float Value);
} // namespace UE::Subsonic::Editor::PlayActionCardModel

namespace UE::Subsonic::Editor
{
	// Event view for Play Source in Sound mode while its Sound is a plain wave or unset (see PlayActionCardModel::HasCard):
	// a wave picker in the row, the wave's lane and a knob per base parameter in the body, and a wave drop on either
	// replacing the Sound.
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
		virtual bool IsAvailable(const FActionEventViewContext& Context) const override;
	};
} // namespace UE::Subsonic::Editor
