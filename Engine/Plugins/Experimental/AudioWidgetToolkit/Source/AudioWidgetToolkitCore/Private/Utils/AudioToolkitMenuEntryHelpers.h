// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/SlateDelegates.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Input/SSpinBox.h"

class FMenuBuilder;
class SWidget;

namespace UE::Audio::WidgetToolkit::MenuEntryHelpers
{
	// Construction parameters for a labelled spin-box context-menu row.
	struct FAudioToolkitSpinBoxMenuEntryParams
	{
		FText Label;
		float MinValue = 0.0f;
		float MaxValue = 1.0f;
		float Delta = 0.01f;
		int32 FractionalDigits = 2;
		float Value = 0.0f;
		SSpinBox<float>::FOnValueChanged OnValueChanged;
	};

	// Adds a color swatch row that opens the color picker when clicked.
	void AddColorMenuEntry(const FText& InLabel, const TAttribute<FLinearColor>& InColor, const FOnLinearColorValueChanged& InOnColorCommitted, const TSharedRef<SWidget>& InParentWidget, FMenuBuilder& OutMenuBuilder);

	// Adds a labelled spin-box row.
	void AddSpinBoxMenuEntry(const FAudioToolkitSpinBoxMenuEntryParams& InParams, FMenuBuilder& OutMenuBuilder);
}
