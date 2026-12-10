// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Simulation.Tags.tag.gen.h"
#include "Simulation.Tags.tag_search_criteria.gen.h"
#include "Simulation.Tags.tag_search_sort_type.gen.h"
#include "VerseTags.Tags.gen.h"

// DEPRECATED: tag_search_criteria is part of the old creative-object tag query API. It is retained as a
// plain data holder for the deprecated GetCreativeObjectsWithTags lookup, which now reads these fields
// directly and queries the entity tag system.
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
	};

}
