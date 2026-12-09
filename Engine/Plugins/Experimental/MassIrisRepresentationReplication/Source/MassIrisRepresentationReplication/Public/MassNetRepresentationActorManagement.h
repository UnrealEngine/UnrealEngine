// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassRepresentationActorManagement.h"
#include "MassNetRepresentationActorManagement.generated.h"

#define UE_API MASSIRISREPRESENTATIONREPLICATION_API

/**
 * Actor management subclass for Iris-replicated Mass entities.
 *
 * On clients (!HasAuthority): suppresses local actor spawning, destruction,
 * and teleport - replicated actors are owned by the server and injected via
 * FMassActorFragment externally.
 *
 * On server / standalone: delegates to UMassRepresentationActorManagement defaults.
 *
 * Follows the same pattern as UInstancedActorsRepresentationActorManagement.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "MassIrisReplication Actor Management"))
class UMassNetRepresentationActorManagement : public UMassRepresentationActorManagement
{
	GENERATED_BODY()

public:
	/**
	 * On clients: returns nullptr without spawning (actors arrive via replication).
	 * On server: delegates to Super.
	 */
	UE_API virtual AActor* GetOrSpawnActor(UMassRepresentationSubsystem& RepresentationSubsystem, FMassEntityManager& EntityManager
		, const FMassEntityHandle MassAgent, const FTransform& Transform, const int16 TemplateActorIndex
		, FMassActorSpawnRequestHandle& InOutSpawnRequestHandle, const float Priority) const override;

	/**
	 * On non-authoritative actors (!HasAuthority()): no-op for both Enable and Disable - the
	 * server owns the actor's enabled state, so we don't touch it (and in particular don't
	 * destroy replicated actors on Disable). On authoritative actors: delegates to Super.
	 */
	UE_API virtual void SetActorEnabled(
		const EMassActorEnabledType EnabledType
		, AActor& Actor
		, const int32 EntityIdx
		, FMassCommandBuffer& CommandBuffer) const override;

	/**
	 * On clients with !HasAuthority(): no-op (server controls replicated actor transforms).
	 * On server: delegates to Super.
	 */
	UE_API virtual void TeleportActor(const FTransform& Transform, AActor& Actor, FMassCommandBuffer& CommandBuffer) const override;

	/**
	 * On server: enables replication on spawned actors so they replicate to clients via Iris.
	 * Mass-spawned actors have bReplicates=false by default (CDO). We set it to true after
	 * spawn so Iris registers them. This fires after DispatchBeginPlay, which is correct:
	 * since bReplicates was false during BeginPlay, Iris didn't auto-register. Calling
	 * SetReplicates(true) here triggers StartReplicatingActor cleanly.
	 */
	UE_API virtual EMassActorSpawnRequestAction OnPostActorSpawn(
		const FMassActorSpawnRequestHandle& SpawnRequestHandle
		, FConstStructView SpawnRequest
		, TSharedRef<FMassEntityManager> EntityManager) const override;
};

#undef UE_API
