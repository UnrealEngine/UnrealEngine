// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Color.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Styling/StyleColors.h"

#include "AudioToolkitFillWidgetSettings.generated.h"

// Default settings
namespace UE::Audio::WidgetToolkit::FillWidgetSettingsDefaults
{
	constexpr float FillAmount = 1.0f;
	constexpr EOrientation FillOrientation = Orient_Vertical;
	constexpr float CornerRadius = 0.0f;

	inline FLinearColor GetDefaultColor()
	{
		return FStyleColors::Background.GetSpecifiedColor();
	}
}

namespace UE::Audio::WidgetToolkit
{
	// The standalone fill widget's settings.
	// The Slate counterpart of FAudioToolkitFillWidgetSettings - keep the two structs in sync.
	struct FAudioToolkitFillWidgetSettingsSlate
	{
		FAudioToolkitFillPainterSettingsSlate FillPainterSettings;
		TAttribute<float> FillAmount = FillWidgetSettingsDefaults::FillAmount;
		TAttribute<TEnumAsByte<EOrientation>> FillOrientation = TEnumAsByte<EOrientation>(FillWidgetSettingsDefaults::FillOrientation);
		TAttribute<float> CornerRadius = FillWidgetSettingsDefaults::CornerRadius;
	};
}

// The standalone fill widget's settings: the layer's fill style plus fill amount, orientation, and corner radius.
// The reflected counterpart of FAudioToolkitFillWidgetSettingsSlate - keep the two structs in sync.
USTRUCT(BlueprintType)
struct FAudioToolkitFillWidgetSettings
{
	GENERATED_BODY()

	// Per-layer fill style.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style", meta = (ShowOnlyInnerProperties))
	FAudioToolkitFillPainterSettings FillPainterSettings;

	// 0..1 portion of the travel the fill covers, from travel start (bottom / left).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FillAmount = UE::Audio::WidgetToolkit::FillWidgetSettingsDefaults::FillAmount;

	// Orientation of the fill's travel.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style")
	TEnumAsByte<EOrientation> FillOrientation = UE::Audio::WidgetToolkit::FillWidgetSettingsDefaults::FillOrientation;

	// Corner radius of the fill's rounded silhouette, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Style", meta = (ClampMin = "0.0"))
	float CornerRadius = UE::Audio::WidgetToolkit::FillWidgetSettingsDefaults::CornerRadius;
};
