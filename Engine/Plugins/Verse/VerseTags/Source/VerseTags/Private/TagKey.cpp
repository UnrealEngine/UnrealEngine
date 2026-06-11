// Copyright Epic Games, Inc. All Rights Reserved.

#include "TagKey.h"

#include "Simulation.Tags.has_tags.gen.h"

#include "Simulation.Tags.has_tags.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TagKey)

FVerseTagKey::FVerseTagKey()
{
	const FGuid G = FGuid::NewGuid();
	InternalKey = CityHash64((char*)&G, sizeof(FGuid));
}

FVerseTagKey::FVerseTagKey(int64 InternalKeyIn)
: InternalKey(InternalKeyIn)
{
}

