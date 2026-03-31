// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Filters/FilterResult.h"
#include "MVVM/Extensions/IOutlinerExtension.h"
#include "MVVM/ViewModelPtr.h"

class FSequencerTrackFilter;
class FSequencerTrackFilterCollection;

namespace UE::Sequencer
{
enum class EItemFilterState : uint8;
struct FFilterResult;

/** Override of the result of a single filter */
struct FFilterOverride
{
	/** The filter this override applies to */
	const FSequencerTrackFilter& Filter;
	/** The state to assume for any items passed to this filter */
	EItemFilterState ResultToApply;

	explicit FFilterOverride(const FSequencerTrackFilter& Filter UE_LIFETIMEBOUND, EItemFilterState ResultToApply)
		: Filter(Filter)
		, ResultToApply(ResultToApply)
	{}
};

/** Holds overrides for various filters. */
struct FRecursiveFilterOverrides
{
	/** Filters in this array should not be evaluated. Instead, just assume FFilterOverride::ResultToApply as result. */
	TArray<FFilterOverride, TInlineAllocator<8>> Overrides;
	
	TOptional<EItemFilterState> FindOverride(const FSequencerTrackFilter& InFilter) const;
	void AddOverride(const FSequencerTrackFilter& InFilter, EItemFilterState InOverride);
};

/** Result of EvaluateFiltersOnItem. */
struct FFilterGroupEvaluation
{
	/** Indicates what to do with the item. */
	EItemFilterState ItemResult;
	
	/** The new overrides to apply to children of the item. */
	FRecursiveFilterOverrides NewRecursiveOverrides;
};

/** Runs all filters and returns Include if any filter passes. */
FFilterGroupEvaluation EvaluateDisjunctive(
	const TViewModelPtr<IOutlinerExtension>& InItem, 
	TConstArrayView<TNotNull<FSequencerTrackFilter*>> InFilters,
	const FRecursiveFilterOverrides& InOverrides
	);

/** Runs all filters and returns Include if all filters pass. */
FFilterGroupEvaluation EvaluateConjunctive(
	const TViewModelPtr<IOutlinerExtension>& InItem, 
	TConstArrayView<TNotNull<FSequencerTrackFilter*>> InFilters,
	const FRecursiveFilterOverrides& InOverrides
	);
}
