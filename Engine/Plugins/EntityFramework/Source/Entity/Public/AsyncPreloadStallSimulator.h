// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// Only enabled in dev builds with WITH_AUTOMATION_WORKER
#define WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG (WITH_AUTOMATION_WORKER && !(UE_BUILD_SHIPPING || UE_BUILD_TEST))

#if WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG

class UClass;

namespace verse
{

class entity;

/**
 * Test-only cheat that keeps replication_component's asset preloading genuinely asynchronous.
 * Preload requests still async load their assets normally, but their completion is held until explicitly released.
 * Even when the request had no pending assets and would otherwise complete within the same tick.
 * Only active while the Entity.Net.AsyncLoading.ForceStall cvar is set
 * Clearing the cvar removes all registrations and fires the held completions.
 */
struct FAsyncPreloadStallSimulator
{
	/** Hold the completion of every preload request made for this entity. */
	ENTITY_API static void AddStalledEntity(entity* Entity);

	/** Hold the completion of component-discovery preloads whose batch contains a component of this class (or a subclass of it). */
	ENTITY_API static void AddStalledComponentClass(entity* Entity, UClass* ComponentClass);

	/** Unregister the stall and fire the held completions that no other registration still covers. Other registrations on the entity stay active. */
	ENTITY_API static void RemoveStalledEntity(entity* Entity);
	ENTITY_API static void RemoveStalledComponentClass(entity* Entity, UClass* ComponentClass);
	ENTITY_API static void RemoveAllStalledEntities();

	ENTITY_API static bool IsEntityStalled(const entity* Entity);
	ENTITY_API static bool IsComponentClassStalled(const entity* Entity, const UClass* ComponentClass);

	/**
	 * Fire the held preload completions that this registration was holding, without unregistering it so future preload requests still stall.
	 * A request also covered by another registration (the entity-wide stall or another stalled class matching its batch) stays held. 
	 * Completions still in flight pass through when their load finishes.
	 */
	ENTITY_API static void ReleaseStalledEntity(entity* Entity);
	ENTITY_API static void ReleaseStalledComponentClass(entity* Entity, UClass* ComponentClass);
};

} // verse

#endif // WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG
