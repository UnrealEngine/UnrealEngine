// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Vector2D.h"
#include "Misc/Attribute.h"
#include "Styling/SlateColor.h"
#include "Styling/StyleColors.h"

#include "AudioToolkitVectorViewerWidgetSettings.generated.h"

namespace UE::Audio::WidgetToolkit::VectorViewerWidgetSettingsDefaults
{
	constexpr float LineThickness = 2.5f;
	constexpr float ScaleFactor = 1.0f;

	inline FSlateColor GetDefaultLineColor()
	{
		return FStyleColors::AccentGreen;
	}

	inline FVector2D GetDefaultDesiredSize()
	{
		return FVector2D(720.0, 720.0);
	}
}

// The struct pairs below are parallel and MUST be kept in sync.

// SWidget side structs
namespace UE::Audio::WidgetToolkit
{
	struct FAudioToolkitVectorViewerWidgetSettingsSlate
	{
		// Style
		TAttribute<FSlateColor> LineColor = VectorViewerWidgetSettingsDefaults::GetDefaultLineColor();
		TAttribute<float> LineThickness = VectorViewerWidgetSettingsDefaults::LineThickness;
		TAttribute<FVector2D> DesiredSize = VectorViewerWidgetSettingsDefaults::GetDefaultDesiredSize();

		// Behavior
		TAttribute<float> ScaleFactor = VectorViewerWidgetSettingsDefaults::ScaleFactor;
	};
}


// UMG / Persistence side structs
USTRUCT(BlueprintType)
struct FAudioToolkitVectorViewerWidgetSettings
{
	GENERATED_BODY()

	// Color of the trace line.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style")
	FSlateColor LineColor = UE::Audio::WidgetToolkit::VectorViewerWidgetSettingsDefaults::GetDefaultLineColor();

	// Thickness of the trace line, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style")
	float LineThickness = UE::Audio::WidgetToolkit::VectorViewerWidgetSettingsDefaults::LineThickness;

	// Desired size of the widget, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style")
	FVector2D DesiredSize = UE::Audio::WidgetToolkit::VectorViewerWidgetSettingsDefaults::GetDefaultDesiredSize();

	// Scales the drawn trace within the widget. 1.0 uses the full display extent.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Behavior", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ScaleFactor = UE::Audio::WidgetToolkit::VectorViewerWidgetSettingsDefaults::ScaleFactor;
};
