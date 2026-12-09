// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityWorldHelpers.h"

#include "Engine/World.h"
#include "Entity.h"

namespace UE::EntityWorldHelpers
{

UWorld* GetWorldFromEntity(const verse::entity* Entity)
{
	if (!Entity)
	{
		return nullptr;
	}

	// Entities that have been initialized should have a valid world.
	UWorld* World = Entity->GetWorld();

	// Use the root entity, if possible.
	if (!World)
	{
		if (const verse::entity* RootEntity = Entity->GetRootEntity())
		{
			World = RootEntity->GetWorld();
		}
	}

	// Check to see if our outer has a world.
	if (!World)
	{
		const UObject* EntityOuter = Entity->GetOuter();
		World = EntityOuter ? EntityOuter->GetWorld() : nullptr;
	}

	// Fallback to checking the root entity's outer. Should be the level.
	if (!World)
	{
		if (const verse::entity* OuterEntity = Cast<verse::entity>(Entity->GetOuter()))
		{
			const verse::entity* RootEntity = OuterEntity->GetRootEntity();
			const UObject* RootOuter = RootEntity ? RootEntity->GetOuter() : nullptr;
			World = RootOuter ? RootOuter->GetWorld() : nullptr;
		}
	}

	return World;
}

} // namespace UE::EntityWorldHelpers
