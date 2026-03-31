// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FilterGroupEvaluation.h"
#include "Containers/Array.h"
#include "Misc/NotNull.h"

class FSequencerTrackFilter_HideIsolate;
class FSequencerTrackFilter_CustomText;
class FSequencerTrackFilter;
class FSequencerTrackFilter_Text;

namespace UE::Sequencer
{
constexpr SIZE_T NumInlineFilters = 8;
template<typename T>
using TFilterArray = TArray<T, TInlineAllocator<NumInlineFilters>>;

/**
 * The filters run by FSequencerFilterBar. The members are specific to the needs of FSequencerFilterBar. 
 * An item passes if the conjunction of filters passes, i.e. all filters pass on the item.
 */
struct FSequencerFilterContext
{
	/** The search box filter, if active. */
	TOptional<TNotNull<FSequencerTrackFilter_Text*>> TextFilter;
	
	/** The isolate / hide / show filter, if active. */
	TOptional<TNotNull<FSequencerTrackFilter_HideIsolate*>> HideIsolate;
	
	TFilterArray<TNotNull<FSequencerTrackFilter*>> CommonFilters;
	
	TFilterArray<TNotNull<FSequencerTrackFilter*>> InternalFilters;
	
	TFilterArray<TNotNull<FSequencerTrackFilter*>> CustomTextFilters;
	
	/** @return Whether the search can be stopped early for a subtree when all overrides are set. Text filters, etc. need to be run on all children. */
	bool HasOnlyCachedFilters() const
	{
		return !TextFilter 
			// HideIsolate doesn't implement Evaluate right now. If you implement it in the future, you can remove this here and add a FRecursiveFilterOverrides member to FSequencerFilterOverrides.
			&& !HideIsolate 
			&& CustomTextFilters.IsEmpty(); 
	}
};

/** Overrides requires by FSequencerFilterBar */
struct FSequencerFilterOverrides
{
	/** Overrides for FSequencerFilterContext::CommonFilters */
	FRecursiveFilterOverrides CommonOverrides;
	/** Overrides for FSequencerFilterContext::InternalFilters */
	FRecursiveFilterOverrides InternalOverrides;
	
	bool HasOverrideForAllFilters(const FSequencerFilterContext& InContext) const
	{
		return CommonOverrides.Overrides.Num() == InContext.CommonFilters.Num() 
			&& InternalOverrides.Overrides.Num() == InContext.InternalFilters.Num();
	}
};

/** Result of calling EvaluateSequencerFilterBar. */
struct FSequencerFilterEvaluation
{
	/** Indicates what to do with the item. */
	EItemFilterState ItemResult;
	
	/** The new overrides to apply to children of the item. */
	FSequencerFilterOverrides NewOverrides;
};

/** Calls FSequencerFilterBase::OnPreFilter on all filters that require it. */
void InvokePreFilter(const FSequencerFilterContext& InFilters);

/** Evaluates the filters if FSequencerFilterBar. */
FSequencerFilterEvaluation EvaluateSequencerFilterBar(
	const TViewModelPtr<IOutlinerExtension>& InItem, 
	const FSequencerFilterContext& InFilters,
	const FSequencerFilterOverrides& InOverrides
	);
}
