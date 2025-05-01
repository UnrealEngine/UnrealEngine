// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SGraphActionMenu.h"
#include "EdGraph/EdGraphSchema.h"
#include "Widgets/Images/SLayeredImage.h"

class SPCGGraphActionWidget : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SPCGGraphActionWidget) {}
		SLATE_ARGUMENT(TSharedPtr<SWidget>, NameWidget)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const FCreateWidgetForActionData* const InCreateData)
	{
		check(InCreateData->Action.IsValid());

		TSharedRef<SWidget> IconWidget = SNullWidget::NullWidget;
		const TSharedPtr<FEdGraphSchemaAction>& Action = InCreateData->Action;

		if (const FSlateBrush* const PrimaryIcon = Action->GetPaletteIcon())
		{
			// @todo_pcg: Support secondary icon/colors for more complex type icons (like Maps)
			const FSlateBrush* const SecondaryIcon = nullptr;
			const FLinearColor SecondaryColor = FLinearColor::White;

			SAssignNew(IconWidget, SLayeredImage, SecondaryIcon, SecondaryColor)
			.DesiredSizeOverride(FVector2D(16))
			.Image(PrimaryIcon);
		}

		TSharedRef<SWidget> NameSlotWidget =
			InArgs._NameWidget
				? InArgs._NameWidget.ToSharedRef()
				: SNew(STextBlock)
				.Text(Action->GetMenuDescription());

		this->ChildSlot
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				IconWidget
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4, 0, 0, 0)
			[
				std::move(NameSlotWidget)
			]
		];
	}
};
