// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SLinkedStatesMoreIndicator.h"

#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "StateTreeEditor"

void SLinkedStatesMoreIndicator::Construct(const FArguments& InArgs)
{
	static constexpr float BadgeWidth = 76.f;
	static constexpr float BadgeHeight = 22.f;

	const FText Label = InArgs._bIsTop ? LOCTEXT("LinkedStatesMoreAbove", "▲ More") : LOCTEXT("LinkedStatesMoreBelow", "▼ More");

	ChildSlot
	.HAlign(HAlign_Center)
	[
		SNew(SBox)
		.WidthOverride(BadgeWidth)
		.HeightOverride(BadgeHeight)
		[
			SNew(SBorder)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.DarkGroupBorder"))
			.BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, 0.5f))
			[
				SNew(STextBlock)
				.Text(Label)
				.TextStyle(FAppStyle::Get(), "SmallText")
				.Justification(ETextJustify::Center)
			]
		]
	];
}

#undef LOCTEXT_NAMESPACE
