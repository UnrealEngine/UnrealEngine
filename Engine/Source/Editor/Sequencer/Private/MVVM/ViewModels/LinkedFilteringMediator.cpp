// Copyright Epic Games, Inc. All Rights Reserved.

#include "LinkedFilteringMediator.h"

#include "Filters/SequencerFilterBar.h"
#include "Filters/SequencerTrackFilterCommands.h"
#include "Filters/Utils/LinkedFilteringViewUtils.h"
#include "Filters/Linking/Mode/ILinkedFilterViewModel.h"
#include "Filters/Linking/Mode/LinkedFilterViewModel.h"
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
	InSequencerCommandList->Append(GetFilterAreaCommandList());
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
