// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Layout/Margin.h"
#include "Math/Color.h"
#include "Misc/Attribute.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Settings/AudioToolkitValueControlSettings.h"
#include "Styling/SlateBrush.h"

#include "AudioToolkitKnobWidgetSettings.generated.h"

// Default settings. The fill layers' shared pieces live in FillPainterSettingsDefaults; the behavior
// block's defaults live in ValueControlSettingsDefaults, shared with the slider.
namespace UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults
{
	/*
	 * Style
	 */

	inline const FLinearColor BackgroundColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	constexpr float BackgroundCornerRadius = 0.0f;
	inline const FMargin BackgroundPadding = FMargin(4.0f);
	inline const FLinearColor TrackBackgroundColor = FLinearColor(0.0f, 0.0f, 0.0f);
	constexpr bool bShowTrack = true;
	constexpr float TrackThickness = 1.0f;
	constexpr float TrackToBodyOffset = 3.0f;
	constexpr float ArcStartAngle = -135.0f;
	constexpr float ArcSweepAngle = 270.0f;
	constexpr bool bShowTicks = false;
	constexpr int32 NumTickIntervals = 8;
	constexpr int32 MajorTickInterval = 4;
	constexpr float TickLength = 2.5f;
	constexpr float TickToTrackOffset = 1.0f;
	constexpr float MajorTickThickness = 1.0f;
	constexpr float MinorTickThickness = 0.75f;

	// The major color matches the ruler's default hash color.
	inline const FLinearColor MajorTickColor = FLinearColor(0.3f, 0.3f, 0.3f);
	inline const FLinearColor MinorTickColor = FLinearColor(0.15f, 0.15f, 0.15f);

	inline const FLinearColor BodyColor = FLinearColor(0.2f, 0.2f, 0.2f);
	constexpr float BodySize = 0.775f;
	inline const FLinearColor BodyOutlineColor = FLinearColor(0.05f, 0.05f, 0.05f);
	constexpr float BodyOutlineThickness = 0.0f;
	constexpr EAudioWidgetToolkitHandleShape IndicatorShape = EAudioWidgetToolkitHandleShape::Solid;
	inline const FLinearColor IndicatorColor = FLinearColor(0.8f, 0.8f, 0.8f);

	// Per-shape indicator sizes, applied when the shape is switched in the editor.
	inline const FVector2D IndicatorSizeSolid = FVector2D(3.0, 14.0);
	inline const FVector2D IndicatorSizeBrush = FVector2D(10.0, 10.0);
	inline const FVector2D IndicatorSize = IndicatorSizeSolid;

	constexpr float IndicatorCornerRadius = 0.0f;
	constexpr float IndicatorRadialOffset = 0.5f;
	inline const FVector2D DesiredSize = FVector2D(80.0, 80.0);
}

namespace UE::Audio::WidgetToolkit::KnobWidgetSettingsUtils
{
	// The track ring paints (and its fill layers apply) only when shown with a thickness and the body leaves
	// room for it. Shared by the dial's paint/hit logic and the UMG wrapper's material gating, over either
	// of the parallel settings structs.
	template <typename SettingsType>
	bool IsTrackVisible(const SettingsType& InSettings)
	{
		return InSettings.bShowTrack && InSettings.TrackThickness > 0.0f && InSettings.BodySize < 1.0f;
	}
}


// The two structs below are parallel and must be kept in sync. The SWidget side holds TAttribute<> fields
// (so callers can bind lambdas per field); the UMG/persistence side is a reflected USTRUCT of the plain
// UPROPERTY equivalents. TAttribute is not reflectable, so the field set is duplicated by design -- when you
// add, remove, or rename a field in one struct, mirror it in the other (and in the widget's SetSettings copy).
// The shared behavior block (mapping, range, step, label fields) lives in AudioToolkitValueControlSettings.h.
// The Background*, Title, Behavior, and Interaction fields are UMG-side only; they reach the base widget through SetBackground and
// SetBehaviorSettings.

// SWidget side structs
namespace UE::Audio::WidgetToolkit
{
	struct FAudioToolkitKnobWidgetSettingsSlate
	{
		/*
		 * Style, in back-to-front paint order
		 */

		FAudioToolkitFillPainterSettingsSlate TrackBackground;
		bool bShowTrack = KnobWidgetSettingsDefaults::bShowTrack;
		FAudioToolkitFillPainterSettingsSlate Fill;
		float TrackThickness = KnobWidgetSettingsDefaults::TrackThickness;
		float TrackToBodyOffset = KnobWidgetSettingsDefaults::TrackToBodyOffset;
		float ArcStartAngle = KnobWidgetSettingsDefaults::ArcStartAngle;
		float ArcSweepAngle = KnobWidgetSettingsDefaults::ArcSweepAngle;
		bool bShowTicks = KnobWidgetSettingsDefaults::bShowTicks;
		int32 NumTickIntervals = KnobWidgetSettingsDefaults::NumTickIntervals;
		int32 MajorTickInterval = KnobWidgetSettingsDefaults::MajorTickInterval;
		float TickLength = KnobWidgetSettingsDefaults::TickLength;
		float TickToTrackOffset = KnobWidgetSettingsDefaults::TickToTrackOffset;
		float MajorTickThickness = KnobWidgetSettingsDefaults::MajorTickThickness;
		float MinorTickThickness = KnobWidgetSettingsDefaults::MinorTickThickness;
		FLinearColor MajorTickColor = KnobWidgetSettingsDefaults::MajorTickColor;
		FLinearColor MinorTickColor = KnobWidgetSettingsDefaults::MinorTickColor;
		FAudioToolkitFillPainterSettingsSlate Body;
		float BodySize = KnobWidgetSettingsDefaults::BodySize;
		FLinearColor BodyOutlineColor = KnobWidgetSettingsDefaults::BodyOutlineColor;
		float BodyOutlineThickness = KnobWidgetSettingsDefaults::BodyOutlineThickness;
		EAudioWidgetToolkitHandleShape IndicatorShape = KnobWidgetSettingsDefaults::IndicatorShape;
		TAttribute<FLinearColor> IndicatorColor;
		FVector2D IndicatorSize = KnobWidgetSettingsDefaults::IndicatorSize;
		float IndicatorCornerRadius = KnobWidgetSettingsDefaults::IndicatorCornerRadius;
		float IndicatorRadialOffset = KnobWidgetSettingsDefaults::IndicatorRadialOffset;
		FSlateBrush IndicatorBrush;
		FVector2D DesiredSize = KnobWidgetSettingsDefaults::DesiredSize;
	};
}


// UMG / Persistence side structs
USTRUCT(BlueprintType)
struct FAudioToolkitKnobWidgetSettings
{
	GENERATED_BODY()

	/*~
	 * Style, in back-to-front paint order
	 */

	// How the background layer, drawn behind the whole widget (dial and label), is filled; the gradient is anchored to the full background (0 = bottom, 1 = top).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Fill"))
	FAudioToolkitFillPainterSettings Background = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::BackgroundColor);

	// Corner radius of the background's rounded silhouette, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Corner Radius", ClampMin = "0.0"))
	float BackgroundCornerRadius = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::BackgroundCornerRadius;

	// Room between the background's edges and the dial and label, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Background", meta = (DisplayName = "Padding"))
	FMargin BackgroundPadding = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::BackgroundPadding;

	// How the arc (groove) layer behind the value fill is filled; the gradient is anchored to the full sweep, a brush to the arc's bounding square.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track Background", meta = (DisplayName = "Fill", EditCondition = "bShowTrack"))
	FAudioToolkitFillPainterSettings TrackBackground = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::TrackBackgroundColor);

	// Whether to draw the track ring (groove and value fill). Off hides the ring; the body keeps its authored size.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track")
	bool bShowTrack = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::bShowTrack;

	// How the value fill arc layer, revealed along the sweep, is filled; the gradient is anchored to the full sweep, a brush to the arc's bounding square.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track", meta = (EditCondition = "bShowTrack"))
	FAudioToolkitFillPainterSettings Fill = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::ValueControlSettingsDefaults::GetDefaultTrackFillColor());

	// Thickness of the track ring, growing from the body's clearance toward the rim, as a fraction of the space between the body (plus its offset) and the dial edge: 1 reaches the dial edge.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track", meta = (DisplayName = "Thickness", ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bShowTrack"))
	float TrackThickness = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::TrackThickness;

	// Gap between the track's inner limit and the body, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track", meta = (DisplayName = "Track To Body Offset", ClampMin = "0.0", EditCondition = "bShowTrack"))
	float TrackToBodyOffset = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::TrackToBodyOffset;

	// Angle of the arc's travel start, in degrees from 12 o'clock, clockwise positive.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track", meta = (DisplayName = "Start Angle", ClampMin = "-180.0", ClampMax = "180.0"))
	float ArcStartAngle = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::ArcStartAngle;

	// Angular travel of the arc, in degrees clockwise from the start angle.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Track", meta = (DisplayName = "Sweep Angle", ClampMin = "10.0", ClampMax = "360.0"))
	float ArcSweepAngle = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::ArcSweepAngle;

	// Whether to draw tick marks across the arc's sweep, measured inward from the dial edge, under the body.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks")
	bool bShowTicks = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::bShowTicks;

	// Number of intervals the sweep is divided into; the ticks sit on the interval boundaries, both ends included.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks", meta = (DisplayName = "Intervals", ClampMin = "1", UIMax = "64", EditCondition = "bShowTicks"))
	int32 NumTickIntervals = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::NumTickIntervals;

	// Every Nth tick from the sweep start is a major tick; 0 makes every tick minor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks", meta = (DisplayName = "Major Interval", ClampMin = "0", EditCondition = "bShowTicks"))
	int32 MajorTickInterval = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::MajorTickInterval;

	// Radial length of each tick, in slate units, measured inward from the dial edge.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks", meta = (DisplayName = "Length", ClampMin = "0.0", EditCondition = "bShowTicks"))
	float TickLength = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::TickLength;

	// Gap between the ticks and the track, in slate units. The ticks and this gap take an outer band of the dial; the body,
	// track, and indicator lay out inside it, so their sizes and offsets are measured against the radius within the band.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks", meta = (DisplayName = "Tick To Track Offset", ClampMin = "0.0", EditCondition = "bShowTicks"))
	float TickToTrackOffset = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::TickToTrackOffset;

	// Width of a major tick across the sweep, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks", meta = (DisplayName = "Major Thickness", ClampMin = "0.0", EditCondition = "bShowTicks"))
	float MajorTickThickness = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::MajorTickThickness;

	// Width of a minor tick across the sweep, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks", meta = (DisplayName = "Minor Thickness", ClampMin = "0.0", EditCondition = "bShowTicks"))
	float MinorTickThickness = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::MinorTickThickness;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks", meta = (DisplayName = "Major Color", EditCondition = "bShowTicks"))
	FLinearColor MajorTickColor = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::MajorTickColor;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Ticks", meta = (DisplayName = "Minor Color", EditCondition = "bShowTicks"))
	FLinearColor MinorTickColor = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::MinorTickColor;

	// How the round knob body layer inside the arc is filled; the gradient is anchored to the body disc's sweep, a brush to the body's bounding square.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Body", meta = (DisplayName = "Fill"))
	FAudioToolkitFillPainterSettings Body = FAudioToolkitFillPainterSettings(UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::BodyColor);

	// Radius of the body, as a fraction of the dial radius: 1 fills the dial, leaving no room for the track ring.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Body", meta = (DisplayName = "Size", ClampMin = "0.0", ClampMax = "1.0"))
	float BodySize = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::BodySize;

	// Color of the solid ring drawn on the inside of the body's rim.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Body", meta = (DisplayName = "Outline Color"))
	FLinearColor BodyOutlineColor = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::BodyOutlineColor;

	// Width of the body outline ring, in slate units; 0 draws no outline.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Body", meta = (DisplayName = "Outline Thickness", ClampMin = "0.0"))
	float BodyOutlineThickness = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::BodyOutlineThickness;

	// Shape of the indicator marking the current value on the body.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Indicator", meta = (DisplayName = "Shape"))
	EAudioWidgetToolkitHandleShape IndicatorShape = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::IndicatorShape;

	// Color of the solid indicator; also used when the brush shape has no brush assigned.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Indicator", meta = (DisplayName = "Color"))
	FLinearColor IndicatorColor = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::IndicatorColor;

	// Size of the indicator, in slate units: X is the width across the sweep, Y the radial length.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Indicator", meta = (DisplayName = "Size", ClampMin = "0.0"))
	FVector2D IndicatorSize = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::IndicatorSize;

	// Corner radius of the solid indicator, in slate units; 0 is a sharp box, half the smaller dimension a circle or capsule. Also used when the brush shape has no brush assigned.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Indicator", meta = (DisplayName = "Corner Radius", ClampMin = "0.0"))
	float IndicatorCornerRadius = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::IndicatorCornerRadius;

	// Where the indicator's center sits along the value direction, as a fraction of the dial radius: 0 is the dial center, 1 the dial's edge.
	// The center stops once the indicator's outer end reaches the dial edge, so values past that point do not move it further.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Indicator", meta = (DisplayName = "Radial Offset", ClampMin = "0.0", ClampMax = "1.0"))
	float IndicatorRadialOffset = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::IndicatorRadialOffset;

	// Brush drawn as the indicator (brush shape), rotated to the value angle. Texture or UI-domain material.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Indicator", meta = (DisplayName = "Brush", EditCondition = "IndicatorShape == EAudioWidgetToolkitHandleShape::Brush", EditConditionHides))
	FSlateBrush IndicatorBrush;

	// Optional caption beside the dial, shared with the slider.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style|Title", meta = (ShowOnlyInnerProperties))
	FAudioToolkitValueControlTitleSettings Title;

	// Desired size of the knob area, in slate units; only consulted by auto-sizing slots and standalone
	// Slate layouts. The knob draws inside the centered square of the allotted area.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style", AdvancedDisplay)
	FVector2D DesiredSize = UE::Audio::WidgetToolkit::KnobWidgetSettingsDefaults::DesiredSize;

	/*~
	 * Behavior
	 */

	// Mapping, range, step grid, and label behavior, shared with the other value controls.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ShowOnlyInnerProperties))
	FAudioToolkitValueControlBehaviorSettings Behavior;

	// Mouse wheel and Ctrl+click reset behavior, shared with the slider.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ShowOnlyInnerProperties))
	FAudioToolkitValueControlInteractionSettings Interaction;
};
