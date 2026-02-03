// Copyright Epic Games, Inc. All Rights Reserved.

#include "SFilterBarSwitcher.h"

#include "SFilterLinkStateSwitcher.h"
#include "Filters/Widgets/SSequencerFilterBar.h"
#include "Filters/ViewModels/Linking/LinkedFilterViewModel.h"

namespace UE::Sequencer
{
void SFilterBarSwitcher::Construct(const FArguments& InArgs)
{
	const TSharedPtr<FLinkedFilterViewModel> LinkedFilterViewModel = InArgs._LinkedFilterViewModel;
	check(LinkedFilterViewModel);
	
	ChildSlot
	[
		SAssignNew(WidgetSwitcher, SFilterLinkStateSwitcher)
		.LinkedFilterViewModel(LinkedFilterViewModel)
		.LinkedContent()
		[
			SNew(SSequencerFilterBar, LinkedFilterViewModel->GetLinkedFilterBarImpl())
			.FilterBarLayout(InArgs._FilterBarLayout)
			.AddMetaData<FTagMetaData>(FTagMetaData(TEXT("SequencerTrackFilters")))
		]
		.InstancedContent()
		[
			SNew(SSequencerFilterBar, LinkedFilterViewModel->GetInstancedFilterBarImpl())
			.FilterBarLayout(InArgs._FilterBarLayout)
			.AddMetaData<FTagMetaData>(FTagMetaData(TEXT("SequencerTrackFilters")))
		]
	];
}

FReply SFilterBarSwitcher::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return WidgetSwitcher->GetActiveWidget()->OnMouseButtonUp(MyGeometry, MouseEvent);
}
} // namespace UE::Sequencer
