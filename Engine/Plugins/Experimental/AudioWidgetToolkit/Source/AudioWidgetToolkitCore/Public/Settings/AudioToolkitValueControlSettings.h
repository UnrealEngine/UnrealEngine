// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Attribute.h"
#include "Styling/StyleColors.h"
#include "UObject/SoftObjectPath.h"
#include "Utils/AudioToolkitValueMapper.h"

#include "AudioToolkitValueControlSettings.generated.h"

// Where the value label sits relative to the interactive element, in layout order: Head is the first
// slot along the layout axis (above for vertical layouts and the knob, left for horizontal), Tail the
// last (below / right). Deliberately not Start/End: the Range's Start/End mean travel order, which
// points the opposite way on a vertical slider.
UENUM(BlueprintType)
enum class EAudioToolkitValueControlLabelPosition : uint8
{
	Head,
	Tail
};

// Shape of a grabbable or marker element (slider handle, knob indicator).
// Solid is a parametric rounded box drawn from color, size, and corner radius.
// Brush draws an authored image.
UENUM(BlueprintType)
enum class EAudioWidgetToolkitHandleShape : uint8
{
	Solid,
	Brush
};


// Default settings shared by every value control (slider, knob).
namespace UE::Audio::WidgetToolkit::ValueControlSettingsDefaults
{
	/*
	 * Style
	 */

	constexpr bool bShowLabel = true;
	inline const FLinearColor LabelBackgroundColor = FLinearColor(0.01f, 0.01f, 0.01f);
	constexpr EAudioToolkitValueControlLabelPosition LabelPosition = EAudioToolkitValueControlLabelPosition::Tail;

	// Resolved at call time to avoid static-init-order issues with FStyleColors.
	inline FLinearColor GetDefaultTrackFillColor()
	{
		return FStyleColors::AccentGreen.GetSpecifiedColor();
	}

	/*
	 * Behavior
	 */

	constexpr EAudioToolkitValueMapping Mapping = EAudioToolkitValueMapping::Linear;
	constexpr float CurveExponent = 1.0f;
	constexpr float RangeStart = 0.0f;
	constexpr float RangeEnd = 1.0f;
	constexpr float ValueStepSize = 0.0f;
	constexpr bool bShowLabelOnlyOnHover = false;
	constexpr bool bLabelReadOnly = false;

	// Units shown after the value for a mapping mode: dB for Decibels, Hz for Frequency, none otherwise.
	inline FText GetUnitsTextForMapping(EAudioToolkitValueMapping InMapping)
	{
		switch (InMapping)
		{
			case EAudioToolkitValueMapping::Decibels:
				return NSLOCTEXT("AudioWidgetToolkit", "ValueControlUnitsDecibels", "dB");
			case EAudioToolkitValueMapping::Frequency:
				return NSLOCTEXT("AudioWidgetToolkit", "ValueControlUnitsFrequency", "Hz");
			default:
				return FText::GetEmpty();
		}
	}
}


// The two structs below are parallel and must be kept in sync. The SWidget side holds TAttribute<> fields
// (so callers can bind lambdas per field); the UMG/persistence side is a reflected USTRUCT of the plain
// UPROPERTY equivalents. TAttribute is not reflectable, so the field set is duplicated by design -- when you
// add, remove, or rename a field in one struct, mirror it in the other (and in the widgets' SetSettings copies).

struct FAudioToolkitValueControlBehaviorSettings;

// SWidget side structs
namespace UE::Audio::WidgetToolkit
{
	// CustomMappingCurve's counterpart is the widget's mapping function (SetCustomMapping).
	struct FAudioToolkitValueControlBehaviorSettingsSlate
	{
		// Converts the reflected behavior block to this mirror. CustomMappingCurve has no slate counterpart;
		// the UMG wrapper adapts the resolved curve through the widget's SetCustomMapping.
		static FAudioToolkitValueControlBehaviorSettingsSlate MakeFrom(const FAudioToolkitValueControlBehaviorSettings& InBehavior);

		/*
		 * Style
		 */

		TAttribute<bool> ShowLabel = ValueControlSettingsDefaults::bShowLabel;

		// Plain color, not a TAttribute: consumed once per settings push (SBorder background), never per paint.
		FLinearColor LabelBackgroundColor = ValueControlSettingsDefaults::LabelBackgroundColor;
		EAudioToolkitValueControlLabelPosition LabelPosition = ValueControlSettingsDefaults::LabelPosition;

		/*
		 * Behavior
		 */

		EAudioToolkitValueMapping Mapping = ValueControlSettingsDefaults::Mapping;
		float CurveExponent = ValueControlSettingsDefaults::CurveExponent;
		FAudioToolkitValueRange Range;
		float ValueStepSize = ValueControlSettingsDefaults::ValueStepSize;
		TAttribute<bool> ShowLabelOnlyOnHover = ValueControlSettingsDefaults::bShowLabelOnlyOnHover;
		bool bLabelReadOnly = ValueControlSettingsDefaults::bLabelReadOnly;
		TAttribute<FText> UnitsText = ValueControlSettingsDefaults::GetUnitsTextForMapping(ValueControlSettingsDefaults::Mapping);
	};
}


// UMG / Persistence side structs
USTRUCT(BlueprintType)
struct FAudioToolkitValueControlBehaviorSettings
{
	GENERATED_BODY()

	/*~
	 * Style
	 */

	// Whether to show the value label at all.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Label")
	bool bShowLabel = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::bShowLabel;

	// Background color of the value/units label.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Label", meta = (DisplayName = "Background Color", EditCondition = "bShowLabel"))
	FLinearColor LabelBackgroundColor = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::LabelBackgroundColor;

	// Where the label sits, in layout order: Head is above (vertical layouts and the knob) or left
	// (horizontal), Tail is below or right.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Label", meta = (DisplayName = "Position", EditCondition = "bShowLabel"))
	EAudioToolkitValueControlLabelPosition LabelPosition = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::LabelPosition;

	/*~
	 * Behavior
	 */

	// How the 0..1 travel position maps to the value. Custom uses the mapping curve.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior")
	EAudioToolkitValueMapping Mapping = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::Mapping;

	// Curve for Custom mapping: maps travel 0..1 to the value, and its output defines the value range.
	// Monotonic curves (either direction) map exactly; direction-changing curves use their monotonic
	// envelope with a warning. A soft path so the Engine-free Core module can carry it; the UMG wrapper resolves it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (AllowedClasses = "/Script/Engine.CurveFloat", EditCondition = "Mapping == EAudioToolkitValueMapping::Custom", EditConditionHides))
	FSoftObjectPath CustomMappingCurve;

	// Curve exponent: > 1 flattens the response toward linear display units (finer low-dB resolution in
	// Decibels, finer high-frequency resolution in Frequency), < 1 exaggerates the mode's natural curve,
	// 1 is neutral. Range endpoints are unaffected.
	// SliderExponent makes the entry's drag spend even travel on both sides of neutral (exponents are reciprocally symmetric).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ClampMin = "0.1", ClampMax = "10.0", UIMin = "0.1", UIMax = "10.0", SliderExponent = "3.5", EditCondition = "Mapping == EAudioToolkitValueMapping::Decibels || Mapping == EAudioToolkitValueMapping::Frequency", EditConditionHides))
	float CurveExponent = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::CurveExponent;

	// Value at the start of travel (bottom for vertical, left for horizontal). Start > End is an
	// intentional inverted control. Hidden in Custom mapping, where the curve's output defines the range.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (EditCondition = "Mapping != EAudioToolkitValueMapping::Custom", EditConditionHides))
	float RangeStart = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::RangeStart;

	// Value at the end of travel (top for vertical, right for horizontal).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (EditCondition = "Mapping != EAudioToolkitValueMapping::Custom", EditConditionHides))
	float RangeEnd = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::RangeEnd;

	// 0 = continuous. > 0 quantizes the value to a grid anchored at the travel-start value (discrete
	// control). Also drives the mouse wheel: one grid step per notch when discrete, 1% of travel when continuous.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ClampMin = "0.0", UIMin = "0.0"))
	float ValueStepSize = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::ValueStepSize;

	// Show the label only while the cursor is over the widget (hidden, not collapsed, so layout is stable).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (EditCondition = "bShowLabel"))
	bool bShowLabelOnlyOnHover = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::bShowLabelOnlyOnHover;

	// Prevent typing into the label's value readout.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (EditCondition = "bShowLabel"))
	bool bLabelReadOnly = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::bLabelReadOnly;

	// Units shown after the value ("dB", "Hz", ...). Hidden when emptied. Set from the mapping when the mapping changes in the editor; editable afterwards.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (EditCondition = "bShowLabel"))
	FText UnitsText = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::GetUnitsTextForMapping(UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::Mapping);
};


namespace UE::Audio::WidgetToolkit
{
	inline FAudioToolkitValueControlBehaviorSettingsSlate FAudioToolkitValueControlBehaviorSettingsSlate::MakeFrom(const FAudioToolkitValueControlBehaviorSettings& InBehavior)
	{
		return FAudioToolkitValueControlBehaviorSettingsSlate{
			.ShowLabel            = InBehavior.bShowLabel,
			.LabelBackgroundColor = InBehavior.LabelBackgroundColor,
			.LabelPosition        = InBehavior.LabelPosition,
			.Mapping              = InBehavior.Mapping,
			.CurveExponent        = InBehavior.CurveExponent,
			.Range                = { .Start = InBehavior.RangeStart, .End = InBehavior.RangeEnd },
			.ValueStepSize        = InBehavior.ValueStepSize,
			.ShowLabelOnlyOnHover = InBehavior.bShowLabelOnlyOnHover,
			.bLabelReadOnly       = InBehavior.bLabelReadOnly,
			.UnitsText            = InBehavior.UnitsText };
	}
}
