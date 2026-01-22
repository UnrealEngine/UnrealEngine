// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSequencerSearchAndFilterRow.h"

#include "Filters/Menus/SequencerViewOptionsMenu.h"
#include "Filters/SequencerFilterBar.h"
#include "Filters/Widgets/SFilterBarIsolateHideShow.h"
#include "Filters/Widgets/SSearchAndFilterWidget.h"
#include "Filters/Widgets/SSequencerSearchBox.h"
#include "Sequencer.h"
#include "Widgets/Sequencer/SAddToSequencerButton.h"
#include "Widgets/Sequencer/SSequencerViewOptionsButton.h"

#define LOCTEXT_NAMESPACE "SSearchAndFilterRow"

namespace UE::Sequencer
{
void SSequencerSearchAndFilterRow::Construct(const FArguments& InArgs)
{
	WeakSequencer = InArgs._Sequencer;
	
	const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin();
	check(SequencerPin);
	
	ChildSlot
	[
		SNew(SHorizontalBox)

		// Add Button
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SAddToSequencerButton)
			.Sequencer(InArgs._Sequencer)
			.ExtenderForAddMenu(InArgs._ExtenderForAddMenu)
		]

		// Advanced Search Filter Combo Button
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(SSearchAndFilterWidget, SequencerPin->GetFilterBar())
			.OnSearchTextChanged(this, &SSequencerSearchAndFilterRow::OnSearchTextChanged)
		]
		
		// View Options Combo Button
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.f, 0.f, 0.f, 0.f)
		[
			SNew(SSequencerViewOptionsButton)
			.Sequencer(InArgs._Sequencer)
		]
	];
}

void SSequencerSearchAndFilterRow::OnSearchTextChanged(const FText& InSearchText)
{
	if (const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin())
	{
		Sequencer->GetNodeTree()->SetTextFilterString(InSearchText.ToString());
	}
}
} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE