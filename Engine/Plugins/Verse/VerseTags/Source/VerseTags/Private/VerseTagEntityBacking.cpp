// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTagEntityBacking.h"

#include "HAL/IConsoleManager.h"

namespace VerseTags
{

namespace
{
	bool bEagerEntityBacking = false;
	FAutoConsoleVariableRef CVarEagerEntityBacking(
		TEXT("VerseTags.EagerEntityBacking"),
		bEagerEntityBacking,
		TEXT("When true, every actor carrying authored Verse tags is given a backing entity with a seeded tag_component at world begin play, ")
		TEXT("making creative-object tags visible to entity queries at the cost of an entity per tagged actor. ")
		TEXT("When false (default) an actor only gets a backing entity once its tags are mutated through has_tags. ")
		TEXT("Read at world start-up; do not change while a world is running."),
		ECVF_Default);
}

bool IsEagerEntityBackingEnabled()
{
	return bEagerEntityBacking;
}

} // namespace VerseTags
