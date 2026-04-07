// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerTrackFilter_StickySelection.h"

#include "Sequencer.h"
#include "Filters/SequencerTrackFilterStickySelectionExtension.h"
#include "Filters/Utils/HierarchyFilterCache.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "UObject/UObjectIterator.h"

namespace UE::Sequencer
{
namespace StickySelection
{
static TArray<TWeakObjectPtr<USequencerTrackFilterStickySelectionExtension>> GetSelectionExtensions()
{
	TArray<TWeakObjectPtr<USequencerTrackFilterStickySelectionExtension>> Extensions;
	for (TObjectIterator<USequencerTrackFilterStickySelectionExtension> ExtensionIt(RF_NoFlags); ExtensionIt; ++ExtensionIt)
	{
		USequencerTrackFilterStickySelectionExtension* PotentialExtension = *ExtensionIt;
		if (PotentialExtension
			&& PotentialExtension->HasAnyFlags(RF_ClassDefaultObject)
			&& !PotentialExtension->GetClass()->HasAnyClassFlags(CLASS_Deprecated | CLASS_Abstract))
		{
			Extensions.Emplace(PotentialExtension);
		}
	}
	return Extensions;
}
}

FSequencerTrackFilter_StickySelection::FSequencerTrackFilter_StickySelection(
	const FSequencer& InSequencer, ISequencerTrackFilters& InFilterInterface, TSharedPtr<FFilterCategory> InCategory
	)
	: FSequencerTrackFilter_HierarchyBased(InFilterInterface, MoveTemp(InCategory))
	, Sequencer(InSequencer)
	, CachedWeakExtensions(StickySelection::GetSelectionExtensions())
{
	if (const TSharedPtr<FSequencerSelection> Selection = GetSequencerSelection())
	{
		Selection->Outliner.OnChanged.AddRaw(this, &FSequencerTrackFilter_StickySelection::OnSelectionChanged);
	}
}

FSequencerTrackFilter_StickySelection::~FSequencerTrackFilter_StickySelection()
{
	if (const TSharedPtr<FSequencerSelection> Selection = GetSequencerSelection())
	{
		Selection->Outliner.OnChanged.RemoveAll(this);
	}
}

FString FSequencerTrackFilter_StickySelection::GetName() const
{
	return StaticName();
}

void FSequencerTrackFilter_StickySelection::OnPreFilter()
{
	const TSharedPtr<FSequencerSelection> Selection = GetSequencerSelection();
	if (!bNeedsPrefilterRebuild || !Selection)
	{
		return;
	}
	bNeedsPrefilterRebuild = false;
	const bool bLastResetCacheOnUpdate = bResetCacheOnUpdate;
	bResetCacheOnUpdate = false;
	
	const FOutlinerSelection& OutlinerSelection = Selection->Outliner;
	const bool bWasCleared = OutlinerSelection.Num() == 0;
	if (bLastResetCacheOnUpdate || bWasCleared)
	{
		FilterCache.Empty(FilterCache.Num());
	}
	
	for (const FViewModelPtr& ViewModel : OutlinerSelection)
	{
		if (!FilterCache.Contains(ViewModel))
		{
			IncludeTree(FilterCache, ViewModel);
		}
	}
	
	FilterCache.Shrink();
}

FFilterResult FSequencerTrackFilter_StickySelection::Evaluate(FSequencerTrackFilterType InItem) const
{
	return EvaluateFilterCache(FilterCache, InItem, EItemFilterState::DoNotCare);
}

TSharedPtr<FSequencerSelection> FSequencerTrackFilter_StickySelection::GetSequencerSelection() const
{
	const TSharedPtr<FSequencerEditorViewModel> RootViewModel = GetSequencer().GetViewModel();
	const TSharedPtr<FSequencerSelection> SequencerSelection = RootViewModel ? RootViewModel->GetSelection() : nullptr;
	return SequencerSelection;
}

void FSequencerTrackFilter_StickySelection::OnSelectionChanged()
{
	bNeedsPrefilterRebuild = true;
	
	const auto ProcessExtension = [this](const TWeakObjectPtr<USequencerTrackFilterStickySelectionExtension>& Extension)
	{
		return Extension.IsValid() && Extension->IsPerformingSelectionThatShouldClearStickySelection(Sequencer);
	};
	const bool bIsExternalSystemClearingStickySelection = Algo::AnyOf(CachedWeakExtensions, ProcessExtension);
	bResetCacheOnUpdate |= Sequencer.IsUpdatingSequencerSelection() || bIsExternalSystemClearingStickySelection;
}
} // namespace UE::Sequencer
