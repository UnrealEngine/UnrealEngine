// Copyright Epic Games, Inc. All Rights Reserved.

#include "LinkedFilteringMediator.h"

#include "Filters/SequencerFilterBar.h"
#include "Filters/SequencerTrackFilterCommands.h"
#include "Filters/Utils/LinkedFilteringViewUtils.h"
#include "Filters/ViewModels/Linking/ILinkedFilterViewModel.h"
#include "Filters/ViewModels/Linking/LinkedFilterViewModel.h"
#include "SequencerNodeTree.h"
#include "Filters/FilterConfigIdentifiers.h"

namespace UE::Sequencer
{
FLinkedFilteringMediator::FLinkedFilteringMediator(
	TWeakPtr<FSequencer> InSequencer, const TSharedRef<FLinkedFilterViewModel>& InSequencerFilterViewModel
	)
	: FFilterAreaManager(ConfigIds::FilterArea_Outliner, MoveTemp(InSequencer), InSequencerFilterViewModel)
{
	GetFilterModel()->OnFilterModeChanged().AddRaw(this, &FLinkedFilteringMediator::OnFilterModeChanged);
	
	const TSharedRef<FSequencerFilterBar> SharedFilterBar = GetFilterModel()->GetLinkedFilterBarImpl();
	SharedFilterBar->OnChangeOutlinerExtensionFilterState().AddRaw(this, &FLinkedFilteringMediator::OnFilterStateChanged_LinkedFilterBar);
	
	const TSharedRef<FSequencerFilterBar> InstancedFilterBar = GetFilterModel()->GetInstancedFilterBarImpl();
	InstancedFilterBar->OnChangeOutlinerExtensionFilterState().AddRaw(this, &FLinkedFilteringMediator::OnFilterStateChanged_InstancedFilterBar);
}

FLinkedFilteringMediator::~FLinkedFilteringMediator()
{
	GetFilterModel()->OnFilterModeChanged().RemoveAll(this);
	
	const TSharedRef<FSequencerFilterBar> SharedFilterBar = GetFilterModel()->GetLinkedFilterBarImpl();
	SharedFilterBar->OnChangeOutlinerExtensionFilterState().RemoveAll(this);
	
	const TSharedRef<FSequencerFilterBar> InstancedFilterBar = GetFilterModel()->GetInstancedFilterBarImpl();
	InstancedFilterBar->OnChangeOutlinerExtensionFilterState().RemoveAll(this);
}

void FLinkedFilteringMediator::BindCommands(const TSharedRef<FUICommandList>& InSequencerCommandList) const
{
	const TSharedRef<FSequencerFilterBar> SharedFilterBar = GetFilterModel()->GetLinkedFilterBarImpl();
	SharedFilterBar->BindCommands();
	
	const TSharedRef<FSequencerFilterBar> InstancedFilterBar = GetFilterModel()->GetInstancedFilterBarImpl();
	InstancedFilterBar->BindCommands();
	
	InSequencerCommandList->MapAction(
		FSequencerTrackFilterCommands::Get().ToggleLinkedFiltering ,
		FExecuteAction::CreateLambda([WeakViewModel = GetFilterModel().ToWeakPtr()] { ToggleLinkedFiltering(WeakViewModel); }),
		FCanExecuteAction::CreateLambda([]{ return IsLinkedFilteringFeatureEnabled(); }),
		FIsActionChecked::CreateLambda([WeakViewModel = GetFilterModel().ToWeakPtr()] { return IsLinkedFilteringActionChecked(WeakViewModel); })
		);
	
	InSequencerCommandList->Append(GetFilterAreaCommandList());
}

bool FLinkedFilteringMediator::ProcessCommandBindings(const FKeyEvent& InKeyEvent) const
{
	if (GetFilterAreaCommandList()->ProcessCommandBindings(InKeyEvent))
	{
		return true;
	}
	
	const TSharedPtr<FUICommandList> ActiveFilterCommandList = GetFilterModel()->GetActiveFilterBar()->GetCommandList();
	return ActiveFilterCommandList && ActiveFilterCommandList->ProcessCommandBindings(InKeyEvent);
}

ELinkedFilterMode FLinkedFilteringMediator::GetFilterMode() const
{
	return GetFilterModel()->GetFilterMode();
}

void FLinkedFilteringMediator::OnFilterModeChanged()
{
	// TODO: The goal of this is to call SetFilteredOut on all items again, but it does more work then it needs to. Instead of rerunning the filter,
	// we could iterate through the hierarchy, and use FSequencerFilterBar::GetFilterData to call SetFilteredOut with the correct filter state.
	GetFilterModel()->GetActiveFilterBar()->RequestFilterUpdate();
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

void FLinkedFilteringMediator::OnFilterStateChanged_InstancedFilterBar(
	const TViewModelPtr<IOutlinerExtension>& InItem, bool bInIsFilteredOut
	) const
{
	if (GetFilterMode() == ELinkedFilterMode::Instanced)
	{
		InItem->SetFilteredOut(bInIsFilteredOut);
	}
}
} // namespace UE::Sequencer
