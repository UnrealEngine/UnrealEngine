// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TaggedObjectQueryWorldSubsystemBase.h"

#include "Simulation.Tags.tag.gen.h"
#include "Simulation.Tags.tag_search_criteria.gen.h"
#include "Simulation.Tags.tag_search_sort_type.gen.h"
#include "VerseTags.Tags.gen.h"

#define UE_API VERSETAGS_API

namespace verse
{
	class tag_search_criteria : public UObject
	{
		TAG_SEARCH_CRITERIA_BODY()

	public:
		// Verse API
		TVal<TArray<TNonNullPtr<verse::tag>>> RequiredTags;
		TVal<TArray<TNonNullPtr<verse::tag>>> PreferredTags;
		TVal<TArray<TNonNullPtr<verse::tag>>> ExclusionTags;
		TVal<Etag_search_sort_type> SortType;

		// Used by the native query subsystem
		UE_API FTaggedObjectFinderEntry GetNativeCriteria();
	};

}

#undef UE_API
