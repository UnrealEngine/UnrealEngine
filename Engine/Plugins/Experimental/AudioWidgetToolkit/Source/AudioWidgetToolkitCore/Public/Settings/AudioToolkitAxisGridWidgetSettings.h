// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Vector2D.h"
#include "Misc/Attribute.h"
#include "Styling/StyleColors.h"
#include "Types/SlateEnums.h"

#include "AudioToolkitAxisGridWidgetSettings.generated.h"

// How the grid subdivides its extent along the chosen orientation.
UENUM(BlueprintType)
enum class EAudioToolkitGridDivideMode : uint8
{
	// Lines placed at even fractions (k / NumDivisions).
	EvenSplit,
	// Recursive midpoint subdivision to a depth of NumDivisions (2^NumDivisions segments).
	MidSplit
};

namespace UE::Audio::WidgetToolkit::AxisGridWidgetSettingsDefaults
{
	constexpr float GridThickness = 1.0f;
	constexpr EAudioToolkitGridDivideMode DivideMode = EAudioToolkitGridDivideMode::MidSplit;
	constexpr int32 NumDivisions = 2;

	inline FSlateColor GetDefaultGridColor()
	{
		return FStyleColors::White25;
	}

	inline FVector2D GetDefaultDesiredSize()
	{
		return FVector2D(128.0, 128.0);
	}
}

// The struct pairs below are parallel and MUST be kept in sync.

// SWidget side structs
namespace UE::Audio::WidgetToolkit
{
	struct FAudioToolkitAxisGridWidgetSettingsSlate
	{
		// Style
		TAttribute<FSlateColor> GridColor = AxisGridWidgetSettingsDefaults::GetDefaultGridColor();
		TAttribute<float> GridThickness = AxisGridWidgetSettingsDefaults::GridThickness;
		TAttribute<FVector2D> DesiredSize = AxisGridWidgetSettingsDefaults::GetDefaultDesiredSize();

		// Behavior
		TAttribute<TEnumAsByte<EOrientation>> Orientation;
		EAudioToolkitGridDivideMode DivideMode = AxisGridWidgetSettingsDefaults::DivideMode;
		int32 NumDivisions = AxisGridWidgetSettingsDefaults::NumDivisions;
	};
}


// UMG / Persistence side structs
USTRUCT(BlueprintType)
struct FAudioToolkitAxisGridWidgetSettings
{
	GENERATED_BODY()

	// Color of the grid lines.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style")
	FSlateColor GridColor = UE::Audio::WidgetToolkit::AxisGridWidgetSettingsDefaults::GetDefaultGridColor();

	// Thickness of the grid lines, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style")
	float GridThickness = UE::Audio::WidgetToolkit::AxisGridWidgetSettingsDefaults::GridThickness;

	// Desired size of the widget, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style")
	FVector2D DesiredSize = UE::Audio::WidgetToolkit::AxisGridWidgetSettingsDefaults::GetDefaultDesiredSize();

	// Axis along which the divisions are placed. Horizontal draws vertical lines, Vertical draws horizontal lines.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior")
	TEnumAsByte<EOrientation> Orientation = Orient_Horizontal;

	// How the extent is subdivided.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior")
	EAudioToolkitGridDivideMode DivideMode = UE::Audio::WidgetToolkit::AxisGridWidgetSettingsDefaults::DivideMode;

	// Even split: number of segments. Mid split: subdivision depth.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ClampMin = "1", ClampMax = "8"))
	int32 NumDivisions = UE::Audio::WidgetToolkit::AxisGridWidgetSettingsDefaults::NumDivisions;
};
