// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SNiagaraAxisDisplayToggle.h"

#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraAxisDisplayToggle"

void SNiagaraAxisDisplayToggle::Construct(const FArguments& InArgs)
{
	ShowAsStored = InArgs._ShowAsStored;

	ChildSlot
	[
		SNew(SButton)
		.IsFocusable(false)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ContentPadding(FMargin(2, 0))
		.ToolTipText(this, &SNiagaraAxisDisplayToggle::GetLabelToolTipText)
		.OnClicked(InArgs._OnClicked)
		.Content()
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 7))
			.ColorAndOpacity(this, &SNiagaraAxisDisplayToggle::GetLabelColor)
			.Text(this, &SNiagaraAxisDisplayToggle::GetLabelText)
		]
	];
}

FText SNiagaraAxisDisplayToggle::GetLabelText() const
{
	return ShowAsStored.Get() ? LOCTEXT("StoredText", "XYZ") : LOCTEXT("LUFText", "LUF");
}

FText SNiagaraAxisDisplayToggle::GetLabelToolTipText() const
{
	return ShowAsStored.Get()
		? LOCTEXT("StoredToolTip", "Showing the stored X / Y / Z values.\nClick to show this value as Left / Up / Forward.")
		: LOCTEXT("LUFToolTip", "Showing this value as Left / Up / Forward.\nClick to show the stored X / Y / Z values.");
}

FSlateColor SNiagaraAxisDisplayToggle::GetLabelColor() const
{
	return ShowAsStored.Get() ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground();
}

#undef LOCTEXT_NAMESPACE
