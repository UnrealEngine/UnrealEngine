// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

#include "AudioToolkitContextMenuLayoutSettings.generated.h"

namespace UE::Audio::WidgetToolkit::ContextMenuLayoutSettingsDefaults
{
	constexpr float LabelWidth = 0.0f;
	constexpr float ValueWidth = 0.0f;
}

// Column widths of a widget's right-click menu rows: every row puts its label in the first column and its control in the
// second. The spin box rows of one menu section share the label column, as wide as their widest label, so the spin boxes line up.
USTRUCT(BlueprintType)
struct FAudioToolkitContextMenuLayoutSettings
{
	GENERATED_BODY()

	// Least width of the label column, in slate units.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context Menu", meta = (ClampMin = "0.0"))
	float LabelWidth = UE::Audio::WidgetToolkit::ContextMenuLayoutSettingsDefaults::LabelWidth;

	// Least width of the control column (color swatch, spin box or option buttons), in slate units. A wider control widens the menu, and every row's control column with it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Context Menu", meta = (ClampMin = "0.0"))
	float ValueWidth = UE::Audio::WidgetToolkit::ContextMenuLayoutSettingsDefaults::ValueWidth;
};
