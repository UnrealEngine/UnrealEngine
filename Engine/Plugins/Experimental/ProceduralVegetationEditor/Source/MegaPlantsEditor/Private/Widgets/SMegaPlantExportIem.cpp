// Copyright Epic Games, Inc. All Rights Reserved.
#include "SMegaPlantExportItem.h"
#include "Widgets/Layout/SBox.h"
#include <Widgets/Text/STextBlock.h>

#define LOCTEXT_NAMESPACE "SMegaPlantExportItem"

void SMegaPlantExportItem::Construct(const FArguments& InArgs)
{
	OnOutputSelectionChanged = InArgs._OnOutputSelectionChanged;
	bIsSelected = InArgs._bIsSelected;
	auto& Name = InArgs._Name;

	auto OnSelectionChanged = [this, Name](ECheckBoxState NewState)
	{
		bIsSelected = NewState == ECheckBoxState::Checked;
		OnOutputSelectionChanged.ExecuteIfBound(Name.ToString(), NewState);
	};

	ChildSlot
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		[
			SNew(SCheckBox)
			.IsChecked(this, &SMegaPlantExportItem::OnCheckBoxState)
			.OnCheckStateChanged_Lambda(OnSelectionChanged)
			.Content()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.Padding(5)
				[
					SNew(STextBlock)
					.Text(InArgs._Name)
				]
			]
		]
	];
}

ECheckBoxState SMegaPlantExportItem::OnCheckBoxState() const
{
	return bIsSelected ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

#undef LOCTEXT_NAMESPACE