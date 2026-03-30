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

void AppendIfActive(FSequencerTrackFilter& InFilter, TArray<TNotNull<FSequencerTrackFilter*>>& InOutFiltersToEvaluate);
inline void AppendIfActive(const TSharedRef<FSequencerTrackFilter>& InFilter, TArray<TNotNull<FSequencerTrackFilter*>>& InOutFiltersToEvaluate) { AppendIfActive(*InFilter, InOutFiltersToEvaluate); }
void AppendIfActive(const TSharedRef<FSequencerTrackFilterCollection>& InCollection, TArray<TNotNull<FSequencerTrackFilter*>>& InOutFiltersToEvaluate);
template <typename TFilterType> requires std::is_base_of_v<FSequencerTrackFilter, TFilterType>
void AppendIfActive(TConstArrayView<TSharedRef<TFilterType>> InFilters, TArray<TNotNull<FSequencerTrackFilter*>>& InOutFiltersToEvaluate);

struct FFilterOverride
{
	const FSequencerTrackFilter& Filter;
	EItemFilterState ResultToApply;

	explicit FFilterOverride(const FSequencerTrackFilter& Filter UE_LIFETIMEBOUND, EItemFilterState ResultToApply)
		: Filter(Filter)
		, ResultToApply(ResultToApply)
	{}
};

struct FRecursiveFilterOverrides
{
	TArray<FFilterOverride, TInlineAllocator<8>> Overrides;
	
	TOptional<EItemFilterState> FindOverride(const FSequencerTrackFilter& InFilter) const;
	void AddOverride(const FSequencerTrackFilter& InFilter, EItemFilterState InOverride);
};

struct FFilterEvaluation
{
	EItemFilterState ItemResult;
	FRecursiveFilterOverrides NewRecursiveOverrides;
};

FFilterEvaluation EvaluateFiltersOnItem(
	const TViewModelPtr<IOutlinerExtension>& InItem, 
	TConstArrayView<TNotNull<FSequencerTrackFilter*>> InFilters,
	const FRecursiveFilterOverrides& InOverrides
	);
}

namespace UE::Sequencer
{
template <typename TFilterType> requires std::is_base_of_v<FSequencerTrackFilter, TFilterType>
void AppendIfActive(TConstArrayView<TSharedRef<TFilterType>> InFilters, TArray<TNotNull<FSequencerTrackFilter*>>& InOutFiltersToEvaluate)
{
	for (const TSharedRef<TFilterType>& Filter : InFilters)
	{
		AppendIfActive(*Filter, InOutFiltersToEvaluate);
	}
}
}
