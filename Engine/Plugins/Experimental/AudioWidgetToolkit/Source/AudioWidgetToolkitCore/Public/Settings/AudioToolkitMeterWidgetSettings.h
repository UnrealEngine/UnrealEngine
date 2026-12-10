// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Layout/Margin.h"
#include "Math/Color.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Settings/AudioToolkitRulerSettings.h"
#include "Settings/AudioToolkitValueControlSettings.h"
#include "Types/SlateEnums.h"

#include "AudioToolkitMeterWidgetSettings.generated.h"

// Default settings
namespace UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults
{
	/*
	 * Style
	 */

	inline const FLinearColor BackgroundColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	constexpr float BackgroundCornerRadius = 0.0f;
	inline const FMargin BackgroundPadding = FMargin(4.0f);
	inline const FLinearColor BarBackgroundColor = FLinearColor(0.0f, 0.0f, 0.0f);
	constexpr EAudioWidgetToolkitFillMode FillMode = EAudioWidgetToolkitFillMode::Gradient;
	constexpr bool bShowPeak = false;
	inline const FLinearColor PeakColor = FLinearColor(0.85f, 0.85f, 0.85f);
	constexpr float PeakThickness = 2.0f;
	constexpr bool bShowClipping = false;
	inline const FLinearColor ClippingColor = FLinearColor(1.0f, 0.0f, 0.0f);
	constexpr float ClippingThickness = 2.0f;
	constexpr float CornerRadius = 0.0f;
	// Bar size; with the default ruler, readout, and background padding around it, the whole meter comes to about 70 x 300.
	inline const FVector2D DesiredSize = FVector2D(32.0, 262.0);
	constexpr bool bShowChannelNames = true;
	constexpr float ChannelSpacing = 4.0f;

	/*
	 * Behavior
	 */

	constexpr EOrientation Orientation = Orient_Vertical;
	constexpr bool bLabelDisplaysPeak = false;

	// The normalized level (the envelope's linear amplitude) read in dB, with a read-only readout; full scale is 0 dB, the envelope's ceiling.
	inline FAudioToolkitValueControlBehaviorSettings MakeBehaviorSettings()
	{
		return FAudioToolkitValueControlBehaviorSettings{
			.Mapping        = EAudioToolkitValueMapping::Decibels,
			.RangeStart     = -60.0f,
			.RangeEnd       = 0.0f,
			.bLabelReadOnly = true,
			.UnitsText      = ValueControlSettingsDefaults::GetUnitsTextForMapping(EAudioToolkitValueMapping::Decibels) };
	}
}

// UMG / Persistence side struct; the SWidget side composes SAudioToolkitFillWidget layers instead of mirroring a Slate struct.
USTRUCT(BlueprintType)
struct FAudioToolkitMeterWidgetSettings
{
	GENERATED_BODY()

	/*~
	 * Style, in back-to-front paint order
	 */

	// How the background layer, drawn behind the whole widget (bar, ruler, and readout), is filled; the gradient is anchored to the full background.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Fill"))
	FAudioToolkitFillPainterSettings Background = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::BackgroundColor);

	// Corner radius of the background's rounded silhouette, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Corner Radius", ClampMin = "0.0"))
	float BackgroundCornerRadius = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::BackgroundCornerRadius;

	// Room between the background's edges and the bar, ruler, and readout, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Padding"))
	FMargin BackgroundPadding = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::BackgroundPadding;

	// How the bar's background layer, drawn behind the value fill, is filled; the gradient is anchored to the full bar.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Bar Background", meta = (DisplayName = "Fill"))
	FAudioToolkitFillPainterSettings BarBackground = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::BarBackgroundColor);

	// How the value fill layer, revealed up to the current level, is filled; gradient stops are soft-blended and anchored to the full bar.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Bar", meta = (DisplayName = "Fill"))
	FAudioToolkitFillPainterSettings Bar = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::FillMode);

	// Whether to draw a line across the bar at the peak level.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Peak")
	bool bShowPeak = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::bShowPeak;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Peak", meta = (DisplayName = "Color", EditCondition = "bShowPeak"))
	FLinearColor PeakColor = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::PeakColor;

	// Thickness of the peak line along the bar's travel, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Peak", meta = (DisplayName = "Thickness", ClampMin = "0.0", EditCondition = "bShowPeak"))
	float PeakThickness = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::PeakThickness;

	// Whether to draw a line across the bar at the clipping level, a fixed threshold marker drawn above the peak line.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Clipping")
	bool bShowClipping = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::bShowClipping;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Clipping", meta = (DisplayName = "Color", EditCondition = "bShowClipping"))
	FLinearColor ClippingColor = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::ClippingColor;

	// Thickness of the clipping line along the bar's travel, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Clipping", meta = (DisplayName = "Thickness", ClampMin = "0.0", EditCondition = "bShowClipping"))
	float ClippingThickness = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::ClippingThickness;

	// Corner radius of the bar's rounded silhouette, in slate units; the bar background and bar layers share it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style", meta = (ClampMin = "0.0"))
	float CornerRadius = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::CornerRadius;

	// Hash lines with value labels beside the bar, following the Behavior block's mapping.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (ShowOnlyInnerProperties))
	FAudioToolkitRulerSettings Ruler = FAudioToolkitRulerSettings(true);

	// Desired size of each channel's bar, in slate units; the ruler, readouts, names, and background padding add to it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style", AdvancedDisplay)
	FVector2D DesiredSize = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::DesiredSize;

	// Caption above (Head) or below (Tail) the meter; hidden while empty.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Title", meta = (ShowOnlyInnerProperties))
	FAudioToolkitValueControlTitleSettings Title;

	// Whether each channel shows its name (its number when it has none), in the readout's font and color. A single
	// channel without a name shows nothing.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Channels")
	bool bShowChannelNames = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::bShowChannelNames;

	// Gap between neighboring channels, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Channels", meta = (ClampMin = "0.0"))
	float ChannelSpacing = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::ChannelSpacing;

	/*~
	 * Behavior
	 */

	// Orientation of the value bar's travel.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior")
	TEnumAsByte<EOrientation> Orientation = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::Orientation;

	// How the normalized level maps to the displayed value (readout and ruler), plus range, step grid, and readout
	// behavior, shared with the value controls.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ShowOnlyInnerProperties))
	FAudioToolkitValueControlBehaviorSettings Behavior = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::MakeBehaviorSettings();

	// Whether the readout shows the peak level instead of the current level; the readout is read-only while it does.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (DisplayName = "Label Displays Peak Value"))
	bool bLabelDisplaysPeak = UE::Audio::WidgetToolkit::MeterWidgetSettingsDefaults::bLabelDisplaysPeak;
};
