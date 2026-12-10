// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Fonts/SlateFontInfo.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Settings/AudioToolkitFillWidgetSettings.h"
#include "Settings/AudioToolkitRulerSettings.h"
#include "Styling/StyleColors.h"
#include "Styling/StyleDefaults.h"

#include "AudioToolkitLoudnessMeterPanelWidgetSettings.generated.h"

// One loudness value the panel shows, in the order the Audio Insights loudness meter lists them.
UENUM(BlueprintType)
enum class EAudioToolkitLoudnessMetric : uint8
{
	// Gated loudness (ITU-R BS.1770) over the last 30 minutes of the analysis, in LUFS.
	Integrated,

	// Loudness over the last 3 seconds, in LUFS.
	ShortTerm,

	// Loudness over the last 400 ms, in LUFS.
	Momentary,

	// Loudness range (EBU Tech 3342): its size in LU as a number, its bounds as a bar.
	LoudnessRange,

	// Highest true peak, in dBTP.
	TruePeak
};

// How the panel's options menu opens.
UENUM(BlueprintType)
enum class EAudioToolkitLoudnessMeterOptionsMenu : uint8
{
	// Right click on the panel.
	ContextMenu,

	// A settings button in the panel's header.
	SettingsButton
};

// Default settings
namespace UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults
{
	constexpr int32 ScaleRange = 60;
	constexpr int32 ScaleOffset = 0;
	constexpr int32 Target = -23;
	constexpr float TruePeakLimit = -1.0f;
	constexpr bool bRelativeScale = false;
	constexpr bool bShowTimer = true;
	constexpr EAudioToolkitLoudnessMeterOptionsMenu OptionsMenu = EAudioToolkitLoudnessMeterOptionsMenu::ContextMenu;
	constexpr int32 ValueFontSize = 14;
	constexpr int32 UnitsFontSize = 6;
	constexpr int32 NameFontSize = 8;

	// The colors of the Audio Insights loudness meter.
	constexpr FLinearColor LoudnessRangeColor = FLinearColor(0.631f, 0.024f, 1.0f, 0.502f);
	constexpr FLinearColor TruePeakColor = FLinearColor(0.019f, 0.497f, 1.0f, 0.502f);

	// Resolved at call time to avoid static-init-order issues with FStyleColors.
	inline FLinearColor GetDefaultMetricColor()
	{
		return FStyleColors::AccentGreen.GetSpecifiedColor().CopyWithNewOpacity(0.5f);
	}

	inline FLinearColor GetDefaultTargetColor()
	{
		return FStyleColors::AccentOrange.GetSpecifiedColor();
	}

	inline TArray<EAudioToolkitLoudnessMetric> MakeDefaultOrder()
	{
		return { EAudioToolkitLoudnessMetric::Integrated, EAudioToolkitLoudnessMetric::ShortTerm, EAudioToolkitLoudnessMetric::Momentary, EAudioToolkitLoudnessMetric::LoudnessRange, EAudioToolkitLoudnessMetric::TruePeak };
	}

	// The bars of the Audio Insights loudness meter.
	inline const FLinearColor BarBackgroundColor = FLinearColor(0.031f, 0.031f, 0.031f, 1.0f);
	constexpr float BarCornerRadius = 0.0f;
	inline const FVector2D BarSize = FVector2D(20.0, 160.0);

	// The Audio Insights loudness meter's scale: a white hash and label every 10 units.
	inline FAudioToolkitRulerSettings MakeRulerSettings()
	{
		FAudioToolkitRulerSettings RulerSettings(true /*bInShowRuler*/);
		RulerSettings.Step = 10.0f;
		RulerSettings.HashColor = FLinearColor::White.CopyWithNewOpacity(0.25f);
		RulerSettings.HashLength = 4.0f;
		RulerSettings.LabelColor = FLinearColor::White;
		RulerSettings.LabelFont = FStyleDefaults::GetFontInfo(8);

		return RulerSettings;
	}
}

// How the panel shows one loudness metric.
USTRUCT(BlueprintType)
struct FAudioToolkitLoudnessMetricDisplaySettings
{
	GENERATED_BODY()

	// Whether the metric has a number tile in the values row.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Display")
	bool bShowValue = false;

	// Whether the metric has a bar tile in the meters row.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Display")
	bool bShowMeter = false;

	// Whether the number tile shows the highest value since the last reset. Short Term, Momentary and True Peak only.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Display")
	bool bHoldMaxForValue = false;

	// Whether the bar tile shows the highest value since the last reset. Short Term, Momentary and True Peak only.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Display")
	bool bHoldMaxForMeter = false;

	// Color of the metric's number and bar.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Display")
	FLinearColor Color = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::GetDefaultMetricColor();
};

// Settings of the loudness meter panel: the Audio Insights loudness meter's scale, reference levels and layout options,
// plus the toolkit's styles.
USTRUCT(BlueprintType)
struct FAudioToolkitLoudnessMeterPanelWidgetSettings
{
	GENERATED_BODY()

	/*~
	 * Style
	 */

	// Background layer, drawn behind the whole panel.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background")
	FAudioToolkitFillWidgetSettings BackgroundSettings;

	// How each bar's background, drawn behind its level, is filled. The level takes the metric's color.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Bars", meta = (DisplayName = "Background"))
	FAudioToolkitFillPainterSettings BarBackground = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::BarBackgroundColor);

	// Corner radius of each bar, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Bars", meta = (DisplayName = "Corner Radius", ClampMin = "0.0"))
	float BarCornerRadius = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::BarCornerRadius;

	// Width of each bar (X), in slate units; the meter tiles widen to fit it.
	// The bars take the height of the meters row.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Bars", meta = (DisplayName = "Size"))
	FVector2D BarSize = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::BarSize;

	// Hash lines with level labels beside each bar.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (ShowOnlyInnerProperties))
	FAudioToolkitRulerSettings Ruler = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::MakeRulerSettings();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Text")
	FSlateFontInfo ValueFont = FStyleDefaults::GetFontInfo(UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::ValueFontSize);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Text")
	FSlateFontInfo UnitsFont = FStyleDefaults::GetFontInfo(UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::UnitsFontSize);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Text")
	FSlateFontInfo NameFont = FStyleDefaults::GetFontInfo(UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::NameFontSize);

	/*~
	 * Behavior
	 */

	// How the options menu opens: right click on the panel, or a settings button in the header.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior")
	EAudioToolkitLoudnessMeterOptionsMenu OptionsMenu = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::OptionsMenu;

	// Whether the header shows the analysis time and its reset button.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior")
	bool bShowTimer = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::bShowTimer;

	// Span of the meters' scale, in LU; the scale runs from ScaleOffset - ScaleRange to ScaleOffset.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Loudness Scale", meta = (ClampMin = "10", ClampMax = "70", UIMin = "10", UIMax = "70"))
	int32 ScaleRange = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::ScaleRange;

	// Top of the meters' scale, in LUFS (dB for the true peak).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Loudness Scale", meta = (ClampMin = "-10", ClampMax = "30", UIMin = "-10", UIMax = "30"))
	int32 ScaleOffset = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::ScaleOffset;

	// Whether loudness values read in LU relative to the target instead of LUFS; the true peak stays in dB.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Loudness Scale")
	bool bRelativeScale = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::bRelativeScale;

	// Target loudness, in LUFS: marked on the loudness bars, and loudness values above it read in red.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Reference Levels", meta = (ClampMin = "-60", ClampMax = "30", UIMin = "-60", UIMax = "30"))
	int32 Target = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::Target;

	// Highest allowed true peak, in dBTP: marked on the true peak bar, and true peaks above it read in red.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Reference Levels", meta = (ClampMin = "-60.0", ClampMax = "30.0", UIMin = "-60.0", UIMax = "30.0"))
	float TruePeakLimit = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::TruePeakLimit;

	// Color of the target and true peak limit lines.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Reference Levels")
	FLinearColor TargetColor = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::GetDefaultTargetColor();

	// The metrics, with the Audio Insights defaults.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Metrics")
	FAudioToolkitLoudnessMetricDisplaySettings Integrated = { .bShowValue = true };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Metrics")
	FAudioToolkitLoudnessMetricDisplaySettings ShortTerm = { .bShowMeter = true };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Metrics")
	FAudioToolkitLoudnessMetricDisplaySettings Momentary = { .bShowMeter = true };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Metrics")
	FAudioToolkitLoudnessMetricDisplaySettings LoudnessRange = { .bShowValue = true, .Color = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::LoudnessRangeColor };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior|Metrics")
	FAudioToolkitLoudnessMetricDisplaySettings TruePeak = { .bShowValue = true, .bHoldMaxForValue = true, .bHoldMaxForMeter = true, .Color = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::TruePeakColor };

	/*~
	 * Layout, changed by dragging tiles: saved with the settings, but not edited from the details panel or Blueprint
	 */

	// Order of the number tiles; a metric missing from it goes at the end.
	UPROPERTY()
	TArray<EAudioToolkitLoudnessMetric> ValueOrder = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::MakeDefaultOrder();

	// Order of the bar tiles; a metric missing from it goes at the end.
	UPROPERTY()
	TArray<EAudioToolkitLoudnessMetric> MeterOrder = UE::Audio::WidgetToolkit::LoudnessMeterPanelWidgetSettingsDefaults::MakeDefaultOrder();
};
