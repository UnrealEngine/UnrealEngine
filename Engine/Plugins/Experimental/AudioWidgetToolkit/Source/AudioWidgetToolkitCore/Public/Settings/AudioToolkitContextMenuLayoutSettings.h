// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "AudioToolkitContextMenuLayoutSettings.generated.h"

namespace UE::Audio::WidgetToolkit::ContextMenuLayoutSettingsDefaults
{
	constexpr float LabelWidth = 150.0f;
	constexpr float ValueWidth = 180.0f;
}

// Column widths of a widget's right-click menu rows: every row puts its label in the first column and its control in the
// second, so the controls line up. Each widget carries its own, so one menu can be made wider than another.
USTRUCT(BlueprintType)
struct FAudioToolkitContextMenuLayoutSettings
{
	GENERATED_BODY()

	// Width of the label column, in slate units. Longer labels are cut short with an ellipsis.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context Menu", meta = (ClampMin = "0.0"))
	float LabelWidth = UE::Audio::WidgetToolkit::ContextMenuLayoutSettingsDefaults::LabelWidth;

	// Width of the control column (color swatch, spin box or option buttons), in slate units. A wider control widens the menu, and every row's control column with it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context Menu", meta = (ClampMin = "0.0"))
	float ValueWidth = UE::Audio::WidgetToolkit::ContextMenuLayoutSettingsDefaults::ValueWidth;
};
