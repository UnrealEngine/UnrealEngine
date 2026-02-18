// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCurveEditorSearchAndFilterRow.h"

#include "Filters/Menus/SequencerTrackFilterMenu.h"
#include "Filters/SequencerFilterBar.h"
#include "Filters/Utils/HideIsolateViewModelUtils.h"
#include "Filters/ViewModels/HideIsolateShowViewModel.h"
#include "Filters/ViewModels/Linking/ILinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/LinkedFilterViewModel.h"
#include "Filters/Widgets/Linking/SFilterLinkStateSwitcher.h"
#include "Filters/Widgets/Linking/SLinkedFilteringToggleButton.h"
#include "Filters/Widgets/SSearchAndFilterWidget.h"
#include "MVVM/Selection/Selection.h"
#include "Sequencer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Sequencer/SSequencerViewOptionsButton.h"

namespace UE::Sequencer
{
namespace CurveEditorRowDetail
{
using FOutlinerExtensionsAttr = TAttribute<TSet<TWeakViewModelPtr<IOutlinerExtension>>>; 

static FOnGetContent MakeDelegate_AddFilterMenuContent(const TSharedRef<FSequencerFilterBar>& InFilterBar)
{
	return FOnGetContent::CreateLambda([Menu = MakeShared<FSequencerTrackFilterMenu>(), WeakFilterBar = InFilterBar.ToWeakPtr()]
	{
		const TSharedPtr<FSequencerFilterBar> FilterBar = WeakFilterBar.Pin();
		return ensure(FilterBar) ? Menu->CreateMenu(FilterBar.ToSharedRef()) : SNullWidget::NullWidget;
	});
}
}

void SCurveEditorSearchAndFilterRow::Construct(const FArguments& InArgs)
{
	WeakSequencer = InArgs._Sequencer;
	FilterModel = InArgs._FilterViewModel;
	
	ChildSlot
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SLinkedFilteringToggleButton, InArgs._FilterViewModel.ToSharedRef())
		]

		// Advanced Search Filter Combo Button
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			MakeFilterContent(InArgs)
		]
	];
}

TSharedRef<SWidget> SCurveEditorSearchAndFilterRow::MakeFilterContent(const FArguments& InArgs)
{
	const auto MakeWidget = [this, &InArgs](const TSharedRef<FSequencerFilterBar>& InFilterBar)
	{
		const TSharedRef<FSequencer> SequencerPin = WeakSequencer.Pin().ToSharedRef();
		const TSharedRef<FHideIsolateShowViewModel> IsolateViewModel = MakeShared<FHideIsolateShowViewModel>(
			InFilterBar, InFilterBar->GetHideIsolateFilter(),
			InArgs._SelectedItems, InArgs._AllItems
			);
		IsolateViewModel->OnRequestScrollToView().Add(InArgs._ScrollItemIntoView);
			
		const TSharedPtr<ISequencerTrackFilters> Filter = StaticCastSharedPtr<ISequencerTrackFilters>(InFilterBar.ToSharedPtr());
		return SNew(SSearchAndFilterWidget, InFilterBar, IsolateViewModel)
			.OnSearchTextChanged(this, &SCurveEditorSearchAndFilterRow::OnSearchTextChanged, Filter)
			.OnMakeAddFilterMenuContent(CurveEditorRowDetail::MakeDelegate_AddFilterMenuContent(InFilterBar));
	};
	
	const TSharedPtr<FLinkedFilterViewModel> LinkedFilterViewModel = InArgs._FilterViewModel;
	return SNew(SFilterLinkStateSwitcher)
		.LinkedFilterViewModel(InArgs._FilterViewModel)
		.LinkedContent() [ MakeWidget(LinkedFilterViewModel->GetLinkedFilterBarImpl()) ]
		.InstancedContent() [ MakeWidget(LinkedFilterViewModel->GetInstancedFilterBarImpl()) ];
}

void SCurveEditorSearchAndFilterRow::OnSearchTextChanged(const FText& InNewText, TSharedPtr<ISequencerTrackFilters> InFilter)
{
	InFilter->SetTextFilterString(InNewText.ToString());
}
} // namespace UE::Sequencer
