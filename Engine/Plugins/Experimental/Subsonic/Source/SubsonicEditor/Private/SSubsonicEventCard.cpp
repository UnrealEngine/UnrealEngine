// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicEventCard.h"

#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleDefaults.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"

namespace UE::Subsonic::Editor
{
	void SSubsonicEventCard::Construct(const FArguments& InArgs)
	{
		IsSelected = InArgs._IsSelected;

		ChildSlot
		[
			// Outer frame: rounded fill + outline. The 1px inset keeps the header and body inside the
			// outline so the card visibly wraps its contents.
			SNew(SBorder)
			.BorderImage(this, &SSubsonicEventCard::GetCardBrush)
			.Padding(1.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					// Header bar with its own rounded-top fill, distinct from the recessed body. The header
					// content supplies its own padding, so the bar itself adds none.
					SNew(SBorder)
					.BorderImage(this, &SSubsonicEventCard::GetHeaderBrush)
					.Padding(0.0f)
					[
						InArgs._HeaderContent.Widget
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(4.0f, 2.0f, 4.0f, 4.0f))
				[
					InArgs._BodyContent.Widget
				]
			]
		];
	}

	const FSlateBrush* SSubsonicEventCard::GetCardBrush() const
	{
		if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			const FName BrushName = IsSelected.Get(false)
				? FName("SubsonicEventCollection.Card.Selected")
				: FName("SubsonicEventCollection.Card");
			if (const FSlateBrush* Brush = SubsonicStyle->GetBrush(BrushName))
			{
				return Brush;
			}
		}

		return FStyleDefaults::GetNoBrush();
	}

	const FSlateBrush* SSubsonicEventCard::GetHeaderBrush() const
	{
		if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			const FName BrushName = IsSelected.Get(false)
				? FName("SubsonicEventCollection.Card.Header.Selected")
				: FName("SubsonicEventCollection.Card.Header");
			if (const FSlateBrush* Brush = SubsonicStyle->GetBrush(BrushName))
			{
				return Brush;
			}
		}

		return FStyleDefaults::GetNoBrush();
	}
} // namespace UE::Subsonic::Editor
