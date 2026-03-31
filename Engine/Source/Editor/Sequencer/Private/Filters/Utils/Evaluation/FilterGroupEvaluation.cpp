// Copyright Epic Games, Inc. All Rights Reserved.

#include "FilterGroupEvaluation.h"

#include "Filters/FilterResult.h"
#include "Filters/SequencerTrackFilterBase.h"
#include "Filters/SequencerTrackFilterCollection.h"
#include "MVVM/ViewModelPtr.h"
#include "MVVM/Extensions/IOutlinerExtension.h"

namespace UE::Sequencer
{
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

namespace FilterGroup
{
template<EItemFilterState TStopCondition, typename TCombineFunc> requires std::is_invocable_r_v<EItemFilterState, TCombineFunc, EItemFilterState, EItemFilterState>
static FFilterGroupEvaluation Evaluate(
	const TViewModelPtr<IOutlinerExtension>& InItem, 
	TConstArrayView<TNotNull<FSequencerTrackFilter*>> InFilters,
	const FRecursiveFilterOverrides& InOverrides,
	TCombineFunc&& InCombineFunc
	)
{
	FFilterGroupEvaluation Result;
	EItemFilterState& ItemResult = Result.ItemResult;
	FRecursiveFilterOverrides& NewOverrides = Result.NewRecursiveOverrides;
	ItemResult = EItemFilterState::DoNotCare;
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
		
		ItemResult = InCombineFunc(Result.ItemResult, FilterResult.ItemState);
		if (ItemResult == TStopCondition) // Short-circuit evaluation of the other filters, to skip unneeded evaluation.
		{
			return Result;
		}
	}
	
	return Result;
}
}

FFilterGroupEvaluation EvaluateDisjunctive(
	const TViewModelPtr<IOutlinerExtension>& InItem, 
	TConstArrayView<TNotNull<FSequencerTrackFilter*>> InFilters,
	const FRecursiveFilterOverrides& InOverrides
	)
{
	return FilterGroup::Evaluate<EItemFilterState::Include>(InItem, InFilters, InOverrides, [](EItemFilterState Left, EItemFilterState Right)
	{
		return CombineDisjunctive(Left, Right);
	});
}

FFilterGroupEvaluation EvaluateConjunctive(
	const TViewModelPtr<IOutlinerExtension>& InItem,
	TConstArrayView<TNotNull<FSequencerTrackFilter*>> InFilters, 
	const FRecursiveFilterOverrides& InOverrides
	)
{
	return FilterGroup::Evaluate<EItemFilterState::Exclude>(InItem, InFilters, InOverrides, [](EItemFilterState Left, EItemFilterState Right)
	{
		return CombineConjunctive(Left, Right);
	});
}
}
