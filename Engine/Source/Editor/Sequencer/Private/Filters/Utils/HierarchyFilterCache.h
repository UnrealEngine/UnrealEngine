// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Filters/FilterResult.h"
#include "MVVM/ViewModelPtr.h"

#define UE_API SEQUENCER_API

namespace UE::Sequencer
{
using FHierarchyFilterCache = TMap<TWeakViewModelPtr<FViewModel>, EFilterResultFlags>;

/**
 * Causes InItem, its parents, and all of InItem's children to pass the filter. 
 * - Adds all InItem and InItem's children with the ApplyResultToChildren flag. 
 * - Adds InItem's parent without the flag.
 */
void IncludeTree(FHierarchyFilterCache& InCache, const FViewModelPtr& InItem);
	
/** 
 * @param InItem The item to evaluate
 * @param InNotIncludedResult What to return when InItem is not in the hiearchy.
 * @return Whether InItem passes the filter result. 
 */
FFilterResult EvaluateFilterCache(const FHierarchyFilterCache& InCache, const FViewModelPtr& InItem, EItemFilterState InNotIncludedResult = EItemFilterState::Exclude);
} // namespace UE::Sequencer

#undef UE_API
