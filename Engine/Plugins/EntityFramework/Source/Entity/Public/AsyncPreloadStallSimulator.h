// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// Only enabled in dev builds with WITH_AUTOMATION_WORKER
#define WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG (WITH_AUTOMATION_WORKER && !(UE_BUILD_SHIPPING || UE_BUILD_TEST))

#if WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG

#include "Iris/ReplicationSystem/NetRefHandle.h"

class UClass;

namespace verse
{

class entity;

/**
 * Test-only cheat that keeps replication_component's asset preloading genuinely asynchronous.
 * Preload requests still async load their assets normally, but their completion is held until explicitly released.
 * Even when the request had no pending assets and would otherwise complete within the same tick.
 * Only active while SetForceStall is on; turning it off removes all registrations and fires the held completions.
 *
 * Entity registrations are keyed by FNetRefHandle, which compares equal across replication systems.
 * A test can therefore register the server entity and have the stall apply to the client copy the next receive instantiates.
 */
struct FAsyncPreloadStallSimulator
{
	/** Arm the simulator. Turning it off removes every registration and fires the held completions. */
	ENTITY_API static void SetForceStall(bool bEnabled);
	ENTITY_API static bool IsForceStallEnabled();

	/** Hold the completion of every preload request made for the entity replicated under this handle, on any peer. */
	ENTITY_API static void AddStalledEntity(UE::Net::FNetRefHandle EntityHandle);

	/** Hold the completion of component-discovery preloads whose batch contains a component of this class (or a subclass of it). */
	ENTITY_API static void AddStalledComponentClass(entity* Entity, UClass* ComponentClass);

	/** Unregister the stall and fire the held completions that no other registration still covers. Other registrations on the entity stay active. */
	ENTITY_API static void RemoveStalledEntity(UE::Net::FNetRefHandle EntityHandle);
	ENTITY_API static void RemoveStalledComponentClass(entity* Entity, UClass* ComponentClass);
	ENTITY_API static void RemoveAllStalledEntities();

	ENTITY_API static bool IsEntityStalled(const entity* Entity);
	ENTITY_API static bool IsComponentClassStalled(const entity* Entity, const UClass* ComponentClass);

	/**
	 * Fire the held preload completions that this registration was holding, without unregistering it so future preload requests still stall.
	 * A request also covered by another registration (a stalled component class matching its batch) stays held.
	 * Completions still in flight pass through when their load finishes.
	 */
	ENTITY_API static void ReleaseStalledEntity(UE::Net::FNetRefHandle EntityHandle);
	ENTITY_API static void ReleaseStalledComponentClass(entity* Entity, UClass* ComponentClass);

	/** The handle the entity replicates under in the local replication system, invalid when it is not replicating. */
	ENTITY_API static UE::Net::FNetRefHandle GetEntityNetRefHandle(const entity* Entity);
};

/**
 * Arms FAsyncPreloadStallSimulator for the scope.
 * Leaving the scope disarms it, which removes every registration and fires the held completions,
 * so an assertion macro returning out of a test cannot leave a preload held.
 */
struct FScopedAsyncPreloadStall
{
	ENTITY_API FScopedAsyncPreloadStall();
	ENTITY_API ~FScopedAsyncPreloadStall();

	FScopedAsyncPreloadStall(const FScopedAsyncPreloadStall&) = delete;
	FScopedAsyncPreloadStall& operator=(const FScopedAsyncPreloadStall&) = delete;
};

} // verse

#endif // WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG
