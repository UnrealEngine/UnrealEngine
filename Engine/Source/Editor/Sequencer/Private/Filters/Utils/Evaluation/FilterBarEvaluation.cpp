// Copyright Epic Games, Inc. All Rights Reserved.

#include "FilterBarEvaluation.h"

#include "Filters/SequencerTrackFilterBase.h"
#include "Filters/Filters/SequencerTrackFilter_HideIsolate.h"
#include "Filters/Filters/SequencerTrackFilter_Text.h"

namespace UE::Sequencer
{
void InvokePreFilter(const FSequencerFilterContext& InFilters)
{
	// Text filters, and isolte/hide/show do not require pre-filter.
	
	for (const TNotNull<FSequencerTrackFilter*> CommonFilter : InFilters.CommonFilters)
	{
		CommonFilter->OnPreFilter();
	}
	
	for (const TNotNull<FSequencerTrackFilter*> InternalFilter : InFilters.InternalFilters)
	{
		InternalFilter->OnPreFilter();
	}
}

namespace FilterEval
{
template<typename TFilter> requires std::is_base_of_v<FSequencerTrackFilter, TFilter>
static EItemFilterState EvaluateFilter(
	const TViewModelPtr<IOutlinerExtension>& InItem, const TOptional<TNotNull<TFilter*>> InFilter
	)
{
	if (!InFilter)
	{
		return EItemFilterState::DoNotCare;
	}
	
	return InFilter.GetValue()->PassesFilter(InItem) ? EItemFilterState::Include : EItemFilterState::Exclude;
}

static EItemFilterState EvaluateFilters(
	const TViewModelPtr<IOutlinerExtension>& InItem, const TConstArrayView<TNotNull<FSequencerTrackFilter*>> InFilters
	)
{
	if (InFilters.Num() == 0)
	{
		return EItemFilterState::DoNotCare;
	}
	
	const bool bPassedAll = Algo::AllOf(InFilters, [&InItem](TNotNull<FSequencerTrackFilter*> CustomTextFilter)
	{
		return CustomTextFilter->PassesFilter(InItem);
	});
	return bPassedAll? EItemFilterState::Include : EItemFilterState::Exclude;
}
}

FSequencerFilterEvaluation EvaluateSequencerFilterBar(
	const TViewModelPtr<IOutlinerExtension>& InItem, 
	const FSequencerFilterContext& InFilters,
	const FSequencerFilterOverrides& InOverrides
	)
{
	FSequencerFilterOverrides NewOverrides = InOverrides;
	
	// The below is sorted in the order we expect to evaluate the fastest.
	
	const EItemFilterState HideIsolateFilterResult = FilterEval::EvaluateFilter(InItem, InFilters.HideIsolate);
	if (!PassesFilterState(HideIsolateFilterResult))
	{
		return FSequencerFilterEvaluation(HideIsolateFilterResult, NewOverrides);
	}
	
	const EItemFilterState TextFilterResult = FilterEval::EvaluateFilter(InItem, InFilters.TextFilter);
	if (!PassesFilterState(TextFilterResult))
	{
		return FSequencerFilterEvaluation(TextFilterResult, NewOverrides);
	}
	
	const EItemFilterState CustomTextResult = FilterEval::EvaluateFilters(InItem, InFilters.CustomTextFilters);
	if (!PassesFilterState(CustomTextResult))
	{
		return FSequencerFilterEvaluation(CustomTextResult, NewOverrides);
	}
	
	// The internal filters act as a pre-filter... before user filters are applied.
	const FFilterGroupEvaluation InternalEval = EvaluateConjunctive(InItem, InFilters.InternalFilters, InOverrides.InternalOverrides);
	NewOverrides.InternalOverrides = InternalEval.NewRecursiveOverrides;
	if (!PassesFilterState(InternalEval.ItemResult))
	{
		return FSequencerFilterEvaluation(InternalEval.ItemResult, NewOverrides);
	}
	
	// The filter pills that the user manually checks and unchecks add or remove items... which encodes an OR condition
	const FFilterGroupEvaluation CommonEval = EvaluateDisjunctive(InItem, InFilters.CommonFilters, InOverrides.CommonOverrides);
	NewOverrides.CommonOverrides = CommonEval.NewRecursiveOverrides;
	if (!PassesFilterState(CommonEval.ItemResult))
	{
		return FSequencerFilterEvaluation(CommonEval.ItemResult, NewOverrides);
	}
	
	// All filter results must pass
	const EItemFilterState CombinedResult = CombineConjunctive(
		TextFilterResult, HideIsolateFilterResult, CommonEval.ItemResult, InternalEval.ItemResult, CustomTextResult
		);
	return FSequencerFilterEvaluation(CombinedResult, NewOverrides);
}
} // namespace UE::Sequencer
