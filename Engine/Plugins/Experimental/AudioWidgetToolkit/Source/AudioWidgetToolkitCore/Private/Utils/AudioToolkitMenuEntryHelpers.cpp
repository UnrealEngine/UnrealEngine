// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/AudioToolkitMenuEntryHelpers.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Math/Vector2D.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"

namespace UE::Audio::WidgetToolkit::MenuEntryHelpers
{
	namespace AudioToolkitMenuEntryHelpersPrivate
	{
		constexpr float MenuEntryWidth = 80.0f;
		constexpr float ColorSwatchHeight = 16.0f;
	}

	void AddColorMenuEntry(const FText& InLabel, const TAttribute<FLinearColor>& InColor, const FOnLinearColorValueChanged& InOnColorCommitted, const TSharedRef<SWidget>& InParentWidget, FMenuBuilder& OutMenuBuilder)
	{
		using namespace AudioToolkitMenuEntryHelpersPrivate;

		OutMenuBuilder.AddWidget(
			SNew(SColorBlock)
			.Color(InColor)
			.Size(FVector2D(MenuEntryWidth, ColorSwatchHeight))
			.OnMouseButtonDown_Lambda([InColor, InOnColorCommitted, InParentWidget](const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
			{
				if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
				{
					return FReply::Unhandled();
				}

				FColorPickerArgs PickerArgs(InColor.Get(), InOnColorCommitted);
				PickerArgs.bUseAlpha = true;
				PickerArgs.ParentWidget = InParentWidget;

				OpenColorPicker(PickerArgs);

				return FReply::Handled();
			}),
			InLabel
		);
	}

	void AddSpinBoxMenuEntry(const FAudioToolkitSpinBoxMenuEntryParams& InParams, FMenuBuilder& OutMenuBuilder)
	{
		using namespace AudioToolkitMenuEntryHelpersPrivate;

		OutMenuBuilder.AddWidget(
			SNew(SSpinBox<float>)
			.MinDesiredWidth(MenuEntryWidth)
			.MinValue(InParams.MinValue)
			.MaxValue(InParams.MaxValue)
			.Delta(InParams.Delta)
			.AlwaysUsesDeltaSnap(true)
			.MinFractionalDigits(InParams.FractionalDigits)
			.MaxFractionalDigits(InParams.FractionalDigits)
			.Value(InParams.Value)
			.OnValueChanged(InParams.OnValueChanged),
			InParams.Label
		);
	}
}
