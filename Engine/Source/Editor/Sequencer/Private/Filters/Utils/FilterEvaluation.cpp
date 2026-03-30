// Copyright Epic Games, Inc. All Rights Reserved.

#include "FilterEvaluation.h"

#include "Filters/FilterResult.h"
#include "Filters/SequencerTrackFilterBase.h"
#include "Filters/SequencerTrackFilterCollection.h"
#include "MVVM/ViewModelPtr.h"
#include "MVVM/Extensions/IOutlinerExtension.h"

namespace UE::Sequencer
{
void AppendIfActive(FSequencerTrackFilter& InFilter, TArray<TNotNull<FSequencerTrackFilter*>>& InOutFiltersToEvaluate)
{
	if (InFilter.IsActive())
	{
		InOutFiltersToEvaluate.Add(&InFilter);
	}
}

void AppendIfActive(const TSharedRef<FSequencerTrackFilterCollection>& InCollection, TArray<TNotNull<FSequencerTrackFilter*>>& InOutFiltersToEvaluate)
{
	InCollection->ForEachFilter([&InOutFiltersToEvaluate](const TSharedRef<FSequencerTrackFilter>& InFilter)
	{
		AppendIfActive(InFilter, InOutFiltersToEvaluate);
		return true;
	});
}

TOptional<EItemFilterState> FRecursiveFilterOverrides::FindOverride(const FSequencerTrackFilter& InFilter) const
{
	for (const FFilterOverride& Override : Overrides)
	{
		if (&Override.Filter == &InFilter)
		{
			return Override.ResultToApply;
		}
	}
	
	return {};
}

void FRecursiveFilterOverrides::AddOverride(const FSequencerTrackFilter& InFilter, EItemFilterState InOverride)
{
	for (FFilterOverride& Override : Overrides)
	{
		if (&Override.Filter == &InFilter)
		{
			Override.ResultToApply = InOverride;
			return;
		}
	}
	
	Overrides.Emplace(InFilter, InOverride);
}

FFilterEvaluation EvaluateFiltersOnItem(
	const TViewModelPtr<IOutlinerExtension>& InItem, 
	TConstArrayView<TNotNull<FSequencerTrackFilter*>> InFilters,
	const FRecursiveFilterOverrides& InOverrides
	)
{
	FFilterEvaluation Result;
	EItemFilterState& ItemResult = Result.ItemResult;
	FRecursiveFilterOverrides& NewOverrides = Result.NewRecursiveOverrides;
	ItemResult = EItemFilterState::Include;
	NewOverrides = InOverrides;
	
	for (const FSequencerTrackFilter* Filter : InFilters)
	{
		const TOptional<EItemFilterState> Override = InOverrides.FindOverride(*Filter);
		const FFilterResult FilterResult = Override 
			? FFilterResult(*Override, EFilterResultFlags::ApplyResultToChildren) 
			: Filter->Evaluate(InItem);
		
		if (EnumHasAnyFlags(FilterResult.Flags, EFilterResultFlags::ApplyResultToChildren))
		{
			NewOverrides.AddOverride(*Filter, FilterResult.ItemState);
		}
		
		ItemResult = Combine(Result.ItemResult, FilterResult.ItemState);
		if (ItemResult == EItemFilterState::Exclude)
		{
			return Result;
		}
	}
	
	return Result;
}
}
