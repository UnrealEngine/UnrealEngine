// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Fonts/SlateFontInfo.h"
#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "Math/Color.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Styling/SlateColor.h"
#include "Styling/StyleColors.h"
#include "Styling/StyleDefaults.h"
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
	inline const FMargin LabelPadding = FMargin(4.0f, 2.0f);
	constexpr EAudioToolkitValueControlLabelPosition LabelPosition = EAudioToolkitValueControlLabelPosition::Tail;

	// The size of the readout's own style font (FEditableTextStyle's default, used by "NormalEditableText").
	constexpr uint16 LabelFontSize = 9;

	constexpr EAudioToolkitValueControlLabelPosition TitlePosition = EAudioToolkitValueControlLabelPosition::Head;
	constexpr uint16 TitleFontSize = 9;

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
	constexpr bool bWheelEnabled = true;
	constexpr bool bResetEnabled = false;
	constexpr float ResetValue = 0.0f;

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


// Text styling shared by the value controls and the meter readout.
namespace UE::Audio::WidgetToolkit::ValueControlSettingsUtils
{
	// The default composite font is not a property: editing Font Family clears it and undo cannot restore it, which
	// would leave the text on the last-resort font (glyph boxes).
	inline FSlateFontInfo ResolveTextFont(const FSlateFontInfo& InFont)
	{
		FSlateFontInfo ResolvedFont = InFont;

		if (!ResolvedFont.HasValidFont())
		{
			ResolvedFont.CompositeFont = FStyleDefaults::GetFontInfo().CompositeFont;
		}

		return ResolvedFont;
	}
}


// The two structs below are parallel and must be kept in sync. The SWidget side holds TAttribute<> fields
// (so callers can bind lambdas per field); the UMG/persistence side is a reflected USTRUCT of the plain
// UPROPERTY equivalents. TAttribute is not reflectable, so the field set is duplicated by design -- when you
// add, remove, or rename a field in one struct, mirror it in the other (and in the widgets' SetSettings copies).
// On the UMG side the fields are split across three USTRUCTs: FAudioToolkitValueControlBehaviorSettings is shared with the
// meter, while FAudioToolkitValueControlTitleSettings and FAudioToolkitValueControlInteractionSettings are embedded only by
// the knob and the slider. The SWidget side keeps them in one struct.

struct FAudioToolkitValueControlBehaviorSettings;
struct FAudioToolkitValueControlInteractionSettings;
struct FAudioToolkitValueControlTitleSettings;

// SWidget side structs
namespace UE::Audio::WidgetToolkit
{
	// CustomMappingCurve's counterpart is the widget's mapping function (SetCustomMapping).
	struct FAudioToolkitValueControlBehaviorSettingsSlate
	{
		// Converts the reflected behavior block to this mirror, leaving the title and interaction fields at their defaults
		// (the meter's form). CustomMappingCurve has no slate counterpart; the UMG wrapper adapts the resolved curve through
		// the widget's SetCustomMapping.
		static FAudioToolkitValueControlBehaviorSettingsSlate MakeFrom(const FAudioToolkitValueControlBehaviorSettings& InBehavior);

		// The knob's and slider's form: also converts their title and interaction blocks.
		static FAudioToolkitValueControlBehaviorSettingsSlate MakeFrom(const FAudioToolkitValueControlBehaviorSettings& InBehavior, const FAudioToolkitValueControlTitleSettings& InTitle, const FAudioToolkitValueControlInteractionSettings& InInteraction);

		/*
		 * Style
		 */

		TAttribute<bool> ShowLabel = ValueControlSettingsDefaults::bShowLabel;

		// Plain color, not a TAttribute: consumed once per settings push (SBorder background), never per paint.
		FLinearColor LabelBackgroundColor = ValueControlSettingsDefaults::LabelBackgroundColor;
		FMargin LabelPadding = ValueControlSettingsDefaults::LabelPadding;
		EAudioToolkitValueControlLabelPosition LabelPosition = ValueControlSettingsDefaults::LabelPosition;

		// Unset text colors keep the text on its style's color (the inherited foreground).
		TAttribute<FSlateColor> LabelTextColor;
		FSlateFontInfo LabelFont = FStyleDefaults::GetFontInfo(ValueControlSettingsDefaults::LabelFontSize);

		// Collapsed while empty.
		FText Title;
		EAudioToolkitValueControlLabelPosition TitlePosition = ValueControlSettingsDefaults::TitlePosition;
		TAttribute<FSlateColor> TitleColor;
		FSlateFontInfo TitleFont = FStyleDefaults::GetFontInfo(ValueControlSettingsDefaults::TitleFontSize);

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
		bool bWheelEnabled = ValueControlSettingsDefaults::bWheelEnabled;

		// Value a Ctrl+click resets to, in mapping units; unset, a Ctrl+click resets only through the widget's OnResetToDefault.
		TOptional<float> ResetValue;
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

	// Room between the label background's edges and the value and units text, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Label", meta = (DisplayName = "Padding", EditCondition = "bShowLabel"))
	FMargin LabelPadding = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::LabelPadding;

	// Where the label sits, in layout order: Head is above (vertical layouts and the knob) or left
	// (horizontal), Tail is below or right.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Label", meta = (DisplayName = "Position", EditCondition = "bShowLabel"))
	EAudioToolkitValueControlLabelPosition LabelPosition = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::LabelPosition;

	// Color of the value and units text; the default follows the inherited foreground color.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Label", meta = (DisplayName = "Text Color", EditCondition = "bShowLabel"))
	FSlateColor LabelTextColor = FSlateColor::UseForeground();

	// Font of the value and units text; the readout's width is measured with it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Label", meta = (DisplayName = "Font", EditCondition = "bShowLabel"))
	FSlateFontInfo LabelFont = FStyleDefaults::GetFontInfo(UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::LabelFontSize);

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
	// On a meter only the readout rounds to the grid; the bar follows the level.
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

// Optional caption beside the interactive element; embedded by the knob and the slider.
USTRUCT(BlueprintType)
struct FAudioToolkitValueControlTitleSettings
{
	GENERATED_BODY()

	// Caption shown beside the interactive element; hidden while empty.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Title")
	FText Title;

	// Where the title sits, in layout order like the label's position. On the label's side, the title sits between the
	// element and the label.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Title", meta = (DisplayName = "Position"))
	EAudioToolkitValueControlLabelPosition TitlePosition = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::TitlePosition;

	// Color of the title text; the default follows the inherited foreground color.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Title", meta = (DisplayName = "Color"))
	FSlateColor TitleColor = FSlateColor::UseForeground();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Title", meta = (DisplayName = "Font"))
	FSlateFontInfo TitleFont = FStyleDefaults::GetFontInfo(UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::TitleFontSize);
};

// Mouse wheel and Ctrl+click reset behavior of the draggable controls; embedded by the knob and the slider.
USTRUCT(BlueprintType)
struct FAudioToolkitValueControlInteractionSettings
{
	GENERATED_BODY()

	// Whether the mouse wheel adjusts the value. Off passes the wheel on, e.g. to a parent scroll box.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior")
	bool bWheelEnabled = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::bWheelEnabled;

	// Whether a Ctrl+click resets the value to ResetValue.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (InlineEditConditionToggle))
	bool bResetEnabled = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::bResetEnabled;

	// Value a Ctrl+click (a press released without dragging) resets to, in mapping units (dB, Hz, ...).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (EditCondition = "bResetEnabled"))
	float ResetValue = UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::ResetValue;
};


namespace UE::Audio::WidgetToolkit
{
	inline FAudioToolkitValueControlBehaviorSettingsSlate FAudioToolkitValueControlBehaviorSettingsSlate::MakeFrom(const FAudioToolkitValueControlBehaviorSettings& InBehavior)
	{
		return MakeFrom(InBehavior, FAudioToolkitValueControlTitleSettings(), FAudioToolkitValueControlInteractionSettings());
	}

	inline FAudioToolkitValueControlBehaviorSettingsSlate FAudioToolkitValueControlBehaviorSettingsSlate::MakeFrom(const FAudioToolkitValueControlBehaviorSettings& InBehavior, const FAudioToolkitValueControlTitleSettings& InTitle, const FAudioToolkitValueControlInteractionSettings& InInteraction)
	{
		// A foreground color stays unset, so the text keeps its style's color.
		const auto MakeTextColor = [](const FSlateColor& InColor)
		{
			return InColor.IsColorSpecified() ? TAttribute<FSlateColor>(InColor) : TAttribute<FSlateColor>();
		};

		return FAudioToolkitValueControlBehaviorSettingsSlate{
			.ShowLabel            = InBehavior.bShowLabel,
			.LabelBackgroundColor = InBehavior.LabelBackgroundColor,
			.LabelPadding         = InBehavior.LabelPadding,
			.LabelPosition        = InBehavior.LabelPosition,
			.LabelTextColor       = MakeTextColor(InBehavior.LabelTextColor),
			.LabelFont            = InBehavior.LabelFont,
			.Title                = InTitle.Title,
			.TitlePosition        = InTitle.TitlePosition,
			.TitleColor           = MakeTextColor(InTitle.TitleColor),
			.TitleFont            = InTitle.TitleFont,
			.Mapping              = InBehavior.Mapping,
			.CurveExponent        = InBehavior.CurveExponent,
			.Range                = { .Start = InBehavior.RangeStart, .End = InBehavior.RangeEnd },
			.ValueStepSize        = InBehavior.ValueStepSize,
			.ShowLabelOnlyOnHover = InBehavior.bShowLabelOnlyOnHover,
			.bLabelReadOnly       = InBehavior.bLabelReadOnly,
			.UnitsText            = InBehavior.UnitsText,
			.bWheelEnabled        = InInteraction.bWheelEnabled,
			.ResetValue           = InInteraction.bResetEnabled ? TOptional<float>(InInteraction.ResetValue) : TOptional<float>() };
	}
}
