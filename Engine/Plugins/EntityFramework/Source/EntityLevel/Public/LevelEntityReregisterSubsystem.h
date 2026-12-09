// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtr.h"

#include "LevelEntityReregisterSubsystem.generated.h"

#define UE_API ENTITYLEVEL_API

class ALevelEntity;

namespace verse
{
class entity;
}

/**
 * Drives scene-add/remove around a global component reregister sweep (FGlobalComponentReregisterContext),
 * which tears down and rebuilds every scene-registered render proxy in the process (e.g. around an FScene
 * destroy/recreate).
 * The sweep drives UActorComponent::OnRegister/OnUnregister directly and never calls
 * AActor::RegisterAllComponents/UnregisterAllComponents, so ALevelEntity-owned subtrees are otherwise
 * invisible to it and need to be walked explicitly.
 *
 * Entities never parented under any ALevelEntity - attached directly to the world's simulation root
 * instead - fall outside that walk entirely, but are just as real a scene participant, so they are
 * covered separately here.
 * Two concrete cases, one per world type this runs in: a Verse agent added via
 * UVerseSimulationSubsystem during play (PIE or a packaged game), and a Sequencer-spawned prefab entity
 * previewed in the editor viewport with no PIE session running at all.
 */
UCLASS(MinimalAPI)
class ULevelEntityReregisterSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UE_API virtual void PostInitialize() override;
	UE_API virtual void Deinitialize() override;

private:
	void OnGlobalComponentReregisterContextCreated();
	void OnGlobalComponentReregisterContextDestroyed();

	// Snapshot of the ALevelEntity actors removed from the scene by the Created handler, so the Destroyed
	// handler re-adds exactly that set. Re-deriving the set by re-walking the world would re-evaluate
	// registration state that can have moved on mid-sweep, leaving an entity removed and never restored.
	TArray<TWeakObjectPtr<ALevelEntity>> ReregisteringLevelEntities;

	// Snapshot of the transient (non-level_entity, non-simulation_entity) children detached from the
	// world's simulation root by the Created handler, so the Destroyed handler can reattach the same
	// objects - GetEntities() on the root can't be re-queried for this set once they're detached.
	TArray<TWeakObjectPtr<verse::entity>> ReregisteringTransientEntities;
};

#undef UE_API
