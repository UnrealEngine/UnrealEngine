// Copyright Epic Games, Inc. All Rights Reserved.

#include "LinkedFilterViewModel.h"

#include "Filters/SequencerFilterBar.h"
#include "Filters/ViewModels/FilterEvaluator.h"

namespace UE::Sequencer
{
FLinkedFilterViewModel::FLinkedFilterViewModel(
	const TSharedRef<FSequencerFilterBar>& InSharedFilterBar,
	const TSharedRef<FSequencerFilterBar>& InInstancedFilterBar,
	const TSharedRef<FFilterEvaluator> InFilterEvaluator
	)
	: LinkedFilterBar(InSharedFilterBar)
	, InstancedFilterBar(InInstancedFilterBar)
	, FilterEvaluator(InFilterEvaluator)
	, ActiveFilterBarUsage(GetActiveFilterBarImpl(), FilterEvaluator)
{}

TSharedRef<FSequencerFilterBar> FLinkedFilterViewModel::GetActiveFilterBarImpl() const
{
	static_assert(static_cast<int32>(ELinkedFilterMode::Count) == 2, "Update this switch");
	switch (FilterMode)
	{
	case ELinkedFilterMode::Linked: return LinkedFilterBar;
	case ELinkedFilterMode::Instanced: return InstancedFilterBar;
	default: checkNoEntry(); return LinkedFilterBar;
	}
}

TSharedRef<FSequencerFilterBar> FLinkedFilterViewModel::GetLinkedFilterBarImpl() const
{
	return LinkedFilterBar;
}

TSharedRef<FSequencerFilterBar> FLinkedFilterViewModel::GetInstancedFilterBarImpl() const
{
	return InstancedFilterBar;
}

void FLinkedFilterViewModel::SetFilterMode(ELinkedFilterMode InNewMode)
{
	if (InNewMode != FilterMode)
	{
		FilterMode = InNewMode;
		
		const TSharedRef<FSequencerFilterBar> NewActiveFilterBar = GetActiveFilterBarImpl();
		ActiveFilterBarUsage = FScopedFilterBarUsage(NewActiveFilterBar, FilterEvaluator);
		OnFilterModeChangedDelegate.Broadcast();
	}
}

TSharedRef<ISequencerTrackFilters> FLinkedFilterViewModel::GetActiveFilterBar() const
{
	return GetActiveFilterBarImpl();
}

TSharedRef<ISequencerTrackFilters> FLinkedFilterViewModel::GetLinkedFilterBar() const
{
	return LinkedFilterBar;
}

TSharedRef<ISequencerTrackFilters> FLinkedFilterViewModel::GetInstancedFilterBar() const
{
	return InstancedFilterBar;
}
} // namespace UE::Sequencer
