// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPickerButton.h"

#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"

namespace UE::ControlRigEditor
{
void SPickerButton::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.OnClicked(InArgs._OnClicked)
		.ContentPadding(0.f)
		.IsFocusable(false)
		[
			SNew(SImage)
			.Image(FAppStyle::GetBrush("Icons.Use"))
			.ColorAndOpacity(FSlateColor::UseForeground())
		]
	];
}
}
