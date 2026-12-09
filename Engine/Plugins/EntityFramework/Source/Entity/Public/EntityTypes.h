// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityTypes.generated.h"

namespace verse
{
class entity;
class component;
}

UENUM()
enum class EEntityNotificationState : uint8
{
	// NOTE: The order of this block is important as it represents the order of initialization
	Created,
	Initializing,
	Initialized,
	AddingToScene,
	AddedToScene,
	BeginningSimulation,
	BeganSimulation,
	EndingSimulation,
	EndedSimulation,
	RemovingFromScene,
	RemovedFromScene,
	Uninitializing,
	Uninitialized,

	// Temporary operation states, NotificationStateForReentrance has the persistent state 
	AddingComponent,
	AddingEntity,
	RemovingComponent,
	RemovingEntity,
	SyncingComponent,

	FirstValidState = Created,
	LastValidState = SyncingComponent,

	TearingDown,
	TearedDown,
	ReInstantiated,
	Unset, // Used for NotificationStateForReentrance while adding components
};


UENUM()
enum class EEntityEndPlayReason: uint8
{
	RemoveFromWorld,
	RemoveFromEntity,
	Destroy
};

namespace UE::SceneGraphUtil
{
#if WITH_EDITOR

	ENTITY_API extern bool GIsTestingRuntimeFlow;

	inline void SetIsTestingRuntimeFlow(const bool bValue)
	{
		GIsTestingRuntimeFlow = bValue;
	}

	/**
	 * Checks if the Entity's world is a game world (includes PIE).
	 * @param Entity The entity to check.
	 * @returns True if the Entity's world is a game world.
	 */
	ENTITY_API bool IsEntityInGameWorld(TNotNull<const verse::entity*> Entity);

	/**
	 * Indicates whether operations from SceneGraphUtil function library should be performed
	 * in the context of a user authoring the scene graph data or as a runtime execution for the given entity.
	 * @param Entity The entity to check.
	 * @returns True if the operations should be performed as user actions, false if they should be performed as a runtime execution.
	 */
	ENTITY_API bool IsAuthoringEntityData(TNotNull<const verse::entity*> Entity);

	/**
	 * Indicates whether operations from SceneGraphUtil function library should be performed
	 * in the context of a user authoring the scene graph data or as a runtime execution for the given component.
	 * @param Component The entity to check.
	 * @returns True if the operations should be performed as user actions, false if they should be performed as a runtime execution.
	 */
	ENTITY_API bool IsAuthoringEntityData(TNotNull<const verse::component*> Component);
#else
	inline void SetIsTestingRuntimeFlow(const bool)
	{
	}
#endif // WITH_EDITOR

	ENTITY_API extern bool GIsEnforcingOneComponentOfAType;
	inline void SetIsEnforcingOneComponentOfAType(const bool bValue)
	{
		GIsEnforcingOneComponentOfAType = bValue;
	}

	ENTITY_API void RestoreIsEnforcingOneComponentOfATypeDefaults();

}

