// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

struct FButtonStyle;
struct FSlateBrush;
struct FSpinBoxStyle;

// Brushes and widget styles the toolkit's widgets need that the core style does not have. Registered by the core module.
namespace UE::Audio::WidgetToolkit::CoreStyle
{
	inline const FName ResetToDefaultBrushName = TEXT("AudioWidgetToolkit.ResetToDefault");
	inline const FName ResetToDefaultButtonStyleName = TEXT("AudioWidgetToolkit.ResetToDefaultButton");
	inline const FName MenuSpinBoxStyleName = TEXT("AudioWidgetToolkit.MenuSpinBox");

	void Register();
	void Unregister();

	// The getters' pointers belong to the style set and are freed by Unregister, at core module shutdown, so they must not be held past it.

	// Null when the style is not registered or has no brush by that name.
	const FSlateBrush* GetBrush(const FName InName);

	// Null when the style is not registered or has no button style by that name.
	const FButtonStyle* GetButtonStyle(const FName InName);

	// Null when the style is not registered or has no spin box style by that name, as when Slate had no app style to build it from.
	const FSpinBoxStyle* GetSpinBoxStyle(const FName InName);
}
