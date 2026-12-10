// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagEntityBacking.h"

#include "HAL/IConsoleManager.h"

namespace VerseTags
{

namespace
{
	bool bEagerEntityBacking = true;
	FAutoConsoleVariableRef CVarEagerEntityBacking(
		TEXT("VerseTags.EagerEntityBacking"),
		bEagerEntityBacking,
		TEXT("When true, every actor carrying authored Verse tags is given a backing entity with a seeded tag_component at world begin play, ")
		TEXT("making creative-object tags visible to entity queries at the cost of an entity per tagged actor. ")
		TEXT("When false an actor only gets a backing entity once its tags are mutated through has_tags. ")
		TEXT("Read at world start-up; do not change while a world is running."),
		ECVF_Default);
}

bool IsEagerEntityBackingEnabled()
{
	return bEagerEntityBacking;
}

} // namespace VerseTags
