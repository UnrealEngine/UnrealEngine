// Copyright Epic Games, Inc. All Rights Reserved.

#include "LinkedFilteringMediator.h"

#include "Filters/SequencerFilterBar.h"
#include "Filters/SequencerTrackFilterCommands.h"
#include "Filters/Utils/LinkedFilteringViewUtils.h"
#include "Filters/ViewModels/Linking/ILinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/LinkedFilterViewModel.h"
#include "SequencerNodeTree.h"

namespace UE::Sequencer
{
FLinkedFilteringMediator::FLinkedFilteringMediator(
	const TSharedRef<FSequencerNodeTree>& InNodeTree,
	const TSharedRef<FLinkedFilterViewModel>& InSequencerFilterViewModel
	)
	: WeakNodeTree(InNodeTree)
	, SequencerFilterViewModel(InSequencerFilterViewModel)
{
	SequencerFilterViewModel->OnFilterModeChanged().AddRaw(this, &FLinkedFilteringMediator::OnFilterModeChanged);
	
	const TSharedRef<FSequencerFilterBar> SharedFilterBar = SequencerFilterViewModel->GetLinkedFilterBarImpl();
	SharedFilterBar->OnRequestUpdate().AddRaw(this, &FLinkedFilteringMediator::OnRequestUpdate_LinkedFilterBar);
	SharedFilterBar->OnChangeOutlinerExtensionFilterState().AddRaw(this, &FLinkedFilteringMediator::OnFilterStateChanged_LinkedFilterBar);
	
	const TSharedRef<FSequencerFilterBar> InstancedFilterBar = SequencerFilterViewModel->GetInstancedFilterBarImpl();
	InstancedFilterBar->OnChangeOutlinerExtensionFilterState().AddRaw(this, &FLinkedFilteringMediator::OnFilterStateChanged_InstancedFilterBar);
	InstancedFilterBar->OnRequestUpdate().AddRaw(this, &FLinkedFilteringMediator::OnRequestUpdate_InstancedFilterBar);
}

FLinkedFilteringMediator::~FLinkedFilteringMediator()
{
	SequencerFilterViewModel->OnFilterModeChanged().RemoveAll(this);
	
	const TSharedRef<FSequencerFilterBar> SharedFilterBar = SequencerFilterViewModel->GetLinkedFilterBarImpl();
	SharedFilterBar->OnChangeOutlinerExtensionFilterState().RemoveAll(this);
	SharedFilterBar->OnRequestUpdate().RemoveAll(this);
	
	const TSharedRef<FSequencerFilterBar> InstancedFilterBar = SequencerFilterViewModel->GetInstancedFilterBarImpl();
	InstancedFilterBar->OnChangeOutlinerExtensionFilterState().RemoveAll(this);
	InstancedFilterBar->OnRequestUpdate().RemoveAll(this);
}

void FLinkedFilteringMediator::BindCommands(const TSharedRef<FUICommandList>& InSequencerCommandList) const
{
	const TSharedRef<FSequencerFilterBar> SharedFilterBar = SequencerFilterViewModel->GetLinkedFilterBarImpl();
	SharedFilterBar->BindCommands();
	
	const TSharedRef<FSequencerFilterBar> InstancedFilterBar = SequencerFilterViewModel->GetInstancedFilterBarImpl();
	InstancedFilterBar->BindCommands();
	
	InSequencerCommandList->MapAction(
		FSequencerTrackFilterCommands::Get().ToggleLinkedFiltering ,
		FExecuteAction::CreateLambda([WeakViewModel = SequencerFilterViewModel.ToWeakPtr()] { ToggleLinkedFiltering(WeakViewModel); }),
		FCanExecuteAction::CreateLambda([]{ return IsLinkedFilteringFeatureEnabled(); }),
		FIsActionChecked::CreateLambda([WeakViewModel = SequencerFilterViewModel.ToWeakPtr()] { return IsLinkedFilteringActionChecked(WeakViewModel); })
		);
}

bool FLinkedFilteringMediator::ProcessCommandBindings(const FKeyEvent& InKeyEvent) const
{
	const TSharedPtr<FUICommandList> CommandList = SequencerFilterViewModel->GetActiveFilterBar()->GetCommandList();
	return CommandList && CommandList->ProcessCommandBindings(InKeyEvent);
}

ELinkedFilterMode FLinkedFilteringMediator::GetFilterMode() const
{
	return SequencerFilterViewModel->GetFilterMode();
}

void FLinkedFilteringMediator::OnFilterModeChanged()
{
	// TODO: The goal of this is to call SetFilteredOut on all items again, but it does more work then it needs to. Instead of rerunning the filter,
	// we could iterate through the hierarchy, and use FSequencerFilterBar::GetFilterData to call SetFilteredOut with the correct filter state.
	SequencerFilterViewModel->GetActiveFilterBar()->RequestFilterUpdate();
}

void FLinkedFilteringMediator::OnFilterStateChanged_LinkedFilterBar(
	const TViewModelPtr<IOutlinerExtension>& InItem, bool bInIsFilteredOut
	) const
{
	if (GetFilterMode() == ELinkedFilterMode::Linked)
	{
		InItem->SetFilteredOut(bInIsFilteredOut);
	}
}

void FLinkedFilteringMediator::OnRequestUpdate_LinkedFilterBar() const
{
	const TSharedPtr<FSequencerNodeTree> NodeTreePin = WeakNodeTree.Pin();
	if (NodeTreePin && GetFilterMode() == ELinkedFilterMode::Linked)
	{
		NodeTreePin->RequestFilterUpdate();
	}
}

void FLinkedFilteringMediator::OnFilterStateChanged_InstancedFilterBar(
	const TViewModelPtr<IOutlinerExtension>& InItem, bool bInIsFilteredOut
	) const
{
	if (GetFilterMode() == ELinkedFilterMode::Instanced)
	{
		InItem->SetFilteredOut(bInIsFilteredOut);
	}
}

void FLinkedFilteringMediator::OnRequestUpdate_InstancedFilterBar() const
{
	const TSharedPtr<FSequencerNodeTree> NodeTreePin = WeakNodeTree.Pin();
	if (NodeTreePin && GetFilterMode() == ELinkedFilterMode::Instanced)
	{
		NodeTreePin->RequestFilterUpdate();
	}
}
} // namespace UE::Sequencer
