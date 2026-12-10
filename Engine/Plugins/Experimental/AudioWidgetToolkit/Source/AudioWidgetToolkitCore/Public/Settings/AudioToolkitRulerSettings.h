// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Fonts/SlateFontInfo.h"
#include "Math/Color.h"
#include "Styling/StyleDefaults.h"

#include "AudioToolkitRulerSettings.generated.h"

// Which side of the bar the ruler sits on: left or right of a vertical bar, above or below a horizontal one.
UENUM(BlueprintType)
enum class EAudioToolkitRulerSide : uint8
{
	LeftOrTop,
	RightOrBottom
};

// Default settings
namespace UE::Audio::WidgetToolkit::RulerSettingsDefaults
{
	constexpr bool bShowRuler = true;
	constexpr float Step = 0.0f;
	constexpr float MinSpacing = 10.0f;
	constexpr EAudioToolkitRulerSide Side = EAudioToolkitRulerSide::LeftOrTop;
	inline const FLinearColor HashColor = FLinearColor(0.3f, 0.3f, 0.3f);
	constexpr float HashLength = 6.0f;
	constexpr float HashThickness = 1.0f;
	constexpr float HashOffset = 4.0f;
	constexpr bool bShowLabels = true;
	constexpr bool bShowLabelUnits = false;
	inline const FLinearColor LabelColor = FLinearColor(0.45f, 0.45f, 0.45f);
	constexpr uint16 LabelFontSize = 7;
	constexpr float LabelGap = 2.0f;
}

// Hash lines with value labels beside a bar, positioned through the owning widget's value mapping.
USTRUCT(BlueprintType)
struct FAudioToolkitRulerSettings
{
	GENERATED_BODY()

	FAudioToolkitRulerSettings() = default;

	// Owners pick their own visibility default.
	explicit FAudioToolkitRulerSettings(bool bInShowRuler)
		: bShowRuler(bInShowRuler)
	{
	}

	// Whether to draw the ruler at all.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler")
	bool bShowRuler = UE::Audio::WidgetToolkit::RulerSettingsDefaults::bShowRuler;

	// Value spacing between hashes, in value units, anchored at 0. 0 picks the finest round spacing whose hashes and
	// labels all fit, so the scale stays even (on reachable values for a discrete control).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (DisplayName = "Ruler Step", ClampMin = "0.0", UIMin = "0.0", EditCondition = "bShowRuler"))
	float Step = UE::Audio::WidgetToolkit::RulerSettingsDefaults::Step;

	// Minimum distance between hashes, in slate units; closer hashes are dropped, keeping round values first.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (DisplayName = "Ruler Min Spacing", ClampMin = "1.0", UIMin = "1.0", EditCondition = "bShowRuler"))
	float MinSpacing = UE::Audio::WidgetToolkit::RulerSettingsDefaults::MinSpacing;

	// Side of the bar the ruler sits on: left/right when vertical, top/bottom when horizontal.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (EditCondition = "bShowRuler"))
	EAudioToolkitRulerSide Side = UE::Audio::WidgetToolkit::RulerSettingsDefaults::Side;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (EditCondition = "bShowRuler"))
	FLinearColor HashColor = UE::Audio::WidgetToolkit::RulerSettingsDefaults::HashColor;

	// Length of each hash line across the travel axis, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (ClampMin = "0.0", EditCondition = "bShowRuler"))
	float HashLength = UE::Audio::WidgetToolkit::RulerSettingsDefaults::HashLength;

	// Thickness of each hash line along the travel axis, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (ClampMin = "0.0", EditCondition = "bShowRuler"))
	float HashThickness = UE::Audio::WidgetToolkit::RulerSettingsDefaults::HashThickness;

	// Gap between the bar-facing edge of the ruler and the hash lines, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (ClampMin = "0.0", EditCondition = "bShowRuler"))
	float HashOffset = UE::Audio::WidgetToolkit::RulerSettingsDefaults::HashOffset;

	// Whether to draw a value label next to each hash.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (EditCondition = "bShowRuler"))
	bool bShowLabels = UE::Audio::WidgetToolkit::RulerSettingsDefaults::bShowLabels;

	// Whether labels repeat the owning widget's units text ("-6 dB" instead of "-6").
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (EditCondition = "bShowRuler && bShowLabels"))
	bool bShowLabelUnits = UE::Audio::WidgetToolkit::RulerSettingsDefaults::bShowLabelUnits;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (EditCondition = "bShowRuler && bShowLabels"))
	FLinearColor LabelColor = UE::Audio::WidgetToolkit::RulerSettingsDefaults::LabelColor;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (EditCondition = "bShowRuler && bShowLabels"))
	FSlateFontInfo LabelFont = FStyleDefaults::GetFontInfo(UE::Audio::WidgetToolkit::RulerSettingsDefaults::LabelFontSize);

	// Gap between a hash line and its label, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (ClampMin = "0.0", EditCondition = "bShowRuler && bShowLabels"))
	float LabelGap = UE::Audio::WidgetToolkit::RulerSettingsDefaults::LabelGap;
};
