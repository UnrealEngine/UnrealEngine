// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Layout/Margin.h"
#include "Math/Color.h"
#include "Misc/Attribute.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Settings/AudioToolkitRulerSettings.h"
#include "Settings/AudioToolkitValueControlSettings.h"
#include "Styling/SlateBrush.h"
#include "Types/SlateEnums.h"

#include "AudioToolkitSliderWidgetSettings.generated.h"

// Default settings. The fill layers' shared pieces live in FillPainterSettingsDefaults; the behavior
// block's defaults live in ValueControlSettingsDefaults, shared with the knob.
namespace UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults
{
	/*
	 * Style
	 */

	inline const FLinearColor BackgroundColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	constexpr float BackgroundCornerRadius = 0.0f;
	inline const FMargin BackgroundPadding = FMargin(4.0f);
	inline const FLinearColor BackplateColor = FLinearColor(0.01f, 0.01f, 0.01f);
	inline const FVector2D BackplateSize = FVector2D(28.0, 458.0);
	inline const float BackplateCornerRadius = static_cast<float>(BackplateSize.X) * 0.5f;
	inline const FLinearColor TrackBackgroundColor = FLinearColor(0.0f, 0.0f, 0.0f);

	// The default track sits 9 units inside the backplate on every side, keeping the rounded caps concentric.
	inline const FVector2D TrackSize = FVector2D(10.0, 440.0);
	inline const float TrackCornerRadius = static_cast<float>(TrackSize.X) * 0.5f;
	constexpr EAudioWidgetToolkitHandleShape HandleShape = EAudioWidgetToolkitHandleShape::Solid;
	inline const FLinearColor HandleColor = FLinearColor(0.2f, 0.2f, 0.2f);
	inline const FVector2D HandleSize = FVector2D(22.0, 22.0);

	// Half the default handle size: a circular handle.
	constexpr float HandleCornerRadius = 11.0f;
	// The label block above the bar adds ~22 units and the background padding 8, so a default drop lands at about 108x488.
	inline const FVector2D DesiredSize = FVector2D(100.0, 458.0);

	/*
	 * Behavior
	 */

	constexpr EOrientation Orientation = Orient_Vertical;
}


// The two structs below are parallel and must be kept in sync. The SWidget side holds TAttribute<> fields
// (so callers can bind lambdas per field); the UMG/persistence side is a reflected USTRUCT of the plain
// UPROPERTY equivalents. TAttribute is not reflectable, so the field set is duplicated by design -- when you
// add, remove, or rename a field in one struct, mirror it in the other (and in the widget's SetSettings copy).
// The shared behavior block (mapping, range, step, label fields) lives in AudioToolkitValueControlSettings.h.
// The Background*, Ruler, Title, Behavior, and Interaction fields are UMG-side only; they reach the widget through SetBackground,
// SetRulerSettings, and SetBehaviorSettings.

// SWidget side structs
namespace UE::Audio::WidgetToolkit
{
	struct FAudioToolkitSliderWidgetSettingsSlate
	{
		/*
		 * Style, in back-to-front paint order; the fill layers' settings flow to the bar's composed fill widgets, not through this struct.
		 */

		FVector2D BackplateSize = SliderWidgetSettingsDefaults::BackplateSize;
		float BackplateCornerRadius = SliderWidgetSettingsDefaults::BackplateCornerRadius;
		FVector2D TrackSize = SliderWidgetSettingsDefaults::TrackSize;
		float TrackCornerRadius = SliderWidgetSettingsDefaults::TrackCornerRadius;
		EAudioWidgetToolkitHandleShape HandleShape = SliderWidgetSettingsDefaults::HandleShape;
		TAttribute<FLinearColor> HandleColor;
		FVector2D HandleSize = SliderWidgetSettingsDefaults::HandleSize;
		float HandleCornerRadius = SliderWidgetSettingsDefaults::HandleCornerRadius;
		FSlateBrush HandleBrush;
		FVector2D DesiredSize = SliderWidgetSettingsDefaults::DesiredSize;

		/*
		 * Behavior
		 */

		TAttribute<TEnumAsByte<EOrientation>> Orientation;
	};
}


// UMG / Persistence side structs
USTRUCT(BlueprintType)
struct FAudioToolkitSliderWidgetSettings
{
	GENERATED_BODY()

	/*~
	 * Style, in back-to-front paint order
	 */

	// How the background layer, drawn behind the whole widget (bar, ruler, and label), is filled; the gradient is anchored to the full background.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Fill"))
	FAudioToolkitFillPainterSettings Background = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::BackgroundColor);

	// Corner radius of the background's rounded silhouette, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Corner Radius", ClampMin = "0.0"))
	float BackgroundCornerRadius = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::BackgroundCornerRadius;

	// Room between the background's edges and the bar, ruler, and label, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Padding"))
	FMargin BackgroundPadding = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::BackgroundPadding;

	// How the backplate layer, drawn behind and around the track, is filled; the gradient is anchored to the full backplate.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Backplate", meta = (DisplayName = "Fill"))
	FAudioToolkitFillPainterSettings Backplate = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::BackplateColor);

	// Size of the backplate rect at the widget's desired size, in slate units, authored for a vertical slider (transposed when horizontal); its length scales with the widget along the travel axis, the cross size stays authored.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Backplate", meta = (DisplayName = "Size", ClampMin = "0.0"))
	FVector2D BackplateSize = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::BackplateSize;

	// Corner radius of the backplate's rounded silhouette, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Backplate", meta = (DisplayName = "Corner Radius", ClampMin = "0.0"))
	float BackplateCornerRadius = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::BackplateCornerRadius;

	// How the track (groove) layer behind the value fill is filled; the gradient is anchored to the full track.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track Background", meta = (DisplayName = "Fill"))
	FAudioToolkitFillPainterSettings TrackBackground = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::TrackBackgroundColor);

	// How the value fill layer, drawn inside the track up to the handle, is filled; the gradient and brush are anchored to the full track.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track")
	FAudioToolkitFillPainterSettings Fill = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::GetDefaultTrackFillColor());

	// Size of the track rect at the widget's desired size, in slate units, authored for a vertical slider (transposed when horizontal); its length scales with the widget along the travel axis, the cross size stays authored, and the handle travels and the value fills along it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track", meta = (DisplayName = "Size", ClampMin = "0.0"))
	FVector2D TrackSize = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::TrackSize;

	// Corner radius of the track's rounded silhouette, in slate units; the track background and value fill share it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track", meta = (DisplayName = "Corner Radius", ClampMin = "0.0"))
	float TrackCornerRadius = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::TrackCornerRadius;

	// Shape of the draggable handle.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Handle", meta = (DisplayName = "Shape"))
	EAudioWidgetToolkitHandleShape HandleShape = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::HandleShape;

	// Color of the solid handle; also used when the brush shape has no brush assigned.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Handle", meta = (DisplayName = "Color"))
	FLinearColor HandleColor = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::HandleColor;

	// Size of the handle, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Handle", meta = (DisplayName = "Size", ClampMin = "0.0"))
	FVector2D HandleSize = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::HandleSize;

	// Corner radius of the solid handle, in slate units; 0 is a sharp box, half the smaller dimension a circle or capsule. Also used when the brush shape has no brush assigned.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Handle", meta = (DisplayName = "Corner Radius", ClampMin = "0.0"))
	float HandleCornerRadius = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::HandleCornerRadius;

	// Brush drawn as the handle (brush shape). Texture or UI-domain material.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Handle", meta = (DisplayName = "Brush", EditCondition = "HandleShape == EAudioWidgetToolkitHandleShape::Brush", EditConditionHides))
	FSlateBrush HandleBrush;

	// Hash lines with value labels beside the backplate, aligned with the handle's travel and following the Behavior block's mapping.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ruler", meta = (ShowOnlyInnerProperties))
	FAudioToolkitRulerSettings Ruler = FAudioToolkitRulerSettings(false);

	// Optional caption beside the bar, shared with the knob.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Title", meta = (ShowOnlyInnerProperties))
	FAudioToolkitValueControlTitleSettings Title;

	// Desired size of the slider bar area for auto-sizing slots, in slate units, authored for a vertical slider and transposed
	// for a horizontal one; the reported size grows to fit the strips and the ruler. The strips render at their authored sizes
	// when the bar's length matches the longest of this, the backplate, and the track lengths, and their lengths scale from that.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style", AdvancedDisplay, meta = (ClampMin = "0.0"))
	FVector2D DesiredSize = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::DesiredSize;

	/*~
	 * Behavior
	 */

	// Orientation of the slider's travel.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior")
	TEnumAsByte<EOrientation> Orientation = UE::Audio::WidgetToolkit::SliderWidgetSettingsDefaults::Orientation;

	// Mapping, range, step grid, and label behavior, shared with the other value controls.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ShowOnlyInnerProperties))
	FAudioToolkitValueControlBehaviorSettings Behavior;

	// Mouse wheel and Ctrl+click reset behavior, shared with the knob.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ShowOnlyInnerProperties))
	FAudioToolkitValueControlInteractionSettings Interaction;
};
