// Copyright Epic Games, Inc. All Rights Reserved.

#include "TagSearchCriteria.h"

#include "VerseTagTypeInfoContainer.h"
#include "VerseTagTypeInfo.h"
#include "TagContainer.h"
#include "Tag.h"
#include "Simulation.Tags.tag_search_sort_type.gen.ipp"
#include "Simulation.Tags.tag_search_criteria.gen.ipp"

FTaggedObjectFinderEntry verse::tag_search_criteria::GetNativeCriteria()
{
	FTaggedObjectFinderEntry Result;
	FVerseTagTypeInfoContainer Tags;
	for (TNonNullPtr<verse::tag> ATag : RequiredTags.Get())
	{
		Tags.AddTag(ATag->GetTagTypeInfo());
	}
	Result.RequiredTags = Tags;

	Tags.Reset();
	for (TNonNullPtr<verse::tag> ATag : PreferredTags.Get())
	{
		Tags.AddTag(ATag->GetTagTypeInfo());
	}
	Result.PreferredTags = Tags;

	Tags.Reset();
	for (TNonNullPtr<verse::tag> ATag : ExclusionTags.Get())
	{
		Tags.AddTag(ATag->GetTagTypeInfo());
	}
	Result.ExclusionTags = Tags;

	return Result;
}
