// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSequencerSearchAndFilterRow.h"

#include "Filters/Menus/SequencerViewOptionsMenu.h"
#include "Filters/SequencerFilterBar.h"
#include "Filters/Utils/HideIsolateViewModelUtils.h"
#include "Filters/ViewModels/HideIsolateShowViewModel.h"
#include "Filters/Widgets/SFilterBarIsolateHideShow.h"
#include "Filters/Widgets/SSearchAndFilterWidget.h"
#include "Filters/Widgets/SSequencerSearchBox.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/Views/SOutlinerView.h"
#include "SSequencer.h"
#include "Sequencer.h"
#include "Widgets/Sequencer/SAddToSequencerButton.h"
#include "Widgets/Sequencer/SSequencerViewOptionsButton.h"

#define LOCTEXT_NAMESPACE "SSearchAndFilterRow"

namespace UE::Sequencer
{
namespace FilterRowDetail
{
using FOutlinerExtensionsAttr = TAttribute<TSet<TWeakViewModelPtr<IOutlinerExtension>>>; 

static FOutlinerExtensionsAttr MakeSelectedTracksAttr(const TSharedRef<FSequencer>& InSequencer)
{
	return FOutlinerExtensionsAttr::CreateLambda([WeakSequencer = InSequencer.ToWeakPtr()]() -> TSet<TWeakViewModelPtr<IOutlinerExtension>>
	{
		const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin();
		if (!SequencerPin)
		{
			return {};
		}
			
		const TSharedPtr<FSequencerSelection> Selection = SequencerPin->GetViewModel()->GetSelection();
		if (!Selection)
		{
			return {};
		}
			
		return Selection->Outliner.GetSelected();
	});
}

static FOutlinerExtensionsAttr MakeAllTracksAttr(const TSharedRef<FSequencer>& InSequencer)
{
	return FOutlinerExtensionsAttr::CreateLambda([WeakSequencer = InSequencer.ToWeakPtr()]()
	{
		const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin();
		return SequencerPin ? GetAllTracks(*SequencerPin->GetViewModel()) : TSet<TWeakViewModelPtr<IOutlinerExtension>>();
	});
}
}
void SSequencerSearchAndFilterRow::Construct(const FArguments& InArgs)
{
	WeakSequencer = InArgs._Sequencer;
	
	const TSharedRef<FSequencer> SequencerPin = WeakSequencer.Pin().ToSharedRef();
	
	const TSharedRef<FSequencerFilterBar> FilterBar = SequencerPin->GetFilterBar();
	const TSharedRef<FHideIsolateShowViewModel> IsolateViewModel = MakeShared<FHideIsolateShowViewModel>(
		FilterBar, FilterBar->GetHideIsolateFilter(),
		FilterRowDetail::MakeSelectedTracksAttr(SequencerPin), FilterRowDetail::MakeAllTracksAttr(SequencerPin)
		);
	IsolateViewModel->OnRequestScrollToView().AddSP(this, &SSequencerSearchAndFilterRow::ScrollIntoView);
	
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
			SAssignNew(FilterRow, SSearchAndFilterWidget, FilterBar, IsolateViewModel)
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

TSharedPtr<SSequencerSearchBox> SSequencerSearchAndFilterRow::GetActiveSearchBox() const
{
	return FilterRow->GetSearchBox();
}

void SSequencerSearchAndFilterRow::OnSearchTextChanged(const FText& InSearchText)
{
	if (const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin())
	{
		Sequencer->GetNodeTree()->SetTextFilterString(InSearchText.ToString());
	}
}

void SSequencerSearchAndFilterRow::ScrollIntoView(const TWeakViewModelPtr<IOutlinerExtension>& InItem)
{
	if (const TSharedPtr<FSequencer> SequencerPin = WeakSequencer.Pin())
	{
		const TSharedRef<SSequencer> SequencerWidget = StaticCastSharedRef<SSequencer>(SequencerPin->GetSequencerWidget());
		SequencerWidget->GetTreeView()->RequestScrollIntoView(InItem);
	}
}
} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE