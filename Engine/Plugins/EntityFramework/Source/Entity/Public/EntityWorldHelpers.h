// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UWorld;

namespace verse
{
	class entity;
}

namespace UE::EntityWorldHelpers
{

/**
 * Resolves the world associated with an entity.
 *
 * entity::GetWorld() returns only the world that was cached when the entity was added to the scene, so it is null
 * for entities that are still initializing or that live under a level-instanced hierarchy. Because entity overrides
 * GetWorld(), UEngine::GetWorldFromContextObject() short-circuits on that same null instead of walking the outer
 * chain, so it fails for those entities too. This walks the root-entity and outer chains as fallbacks.
 *
 * @param	Entity	Entity to resolve a world for, may be null
 * @returns	The resolved world, or nullptr if no world could be found
 */
ENTITY_API UWorld* GetWorldFromEntity(const verse::entity* Entity);

}
