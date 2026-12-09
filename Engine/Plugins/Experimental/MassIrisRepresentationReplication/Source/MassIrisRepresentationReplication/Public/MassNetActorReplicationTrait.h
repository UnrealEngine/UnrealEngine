// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassNetReplicationTrait.h"
#include "MassNetActorReplicationTrait.generated.h"

#define UE_API MASSIRISREPRESENTATIONREPLICATION_API

/**
 * Single drop-in trait for entities that need Iris fragment replication AND actor-entity
 * binding via UMassAgentComponent.
 *
 * Inherits from UMassNetReplicationTrait (which sets up MassIrisReplication fragment
 * replication plumbing) and adds:
 *   - FMassNetworkIDFragment so server-assigned NetIDs flow through the Iris creation
 *     header and into client entities.
 *   - On clients: FMassNetClientActorReplicatedTag and a requirement on FMassActorFragment so
 *     processors can identify net-replicated entities and bind actors to them.
 *
 * This trait does NOT mutate FMassRepresentationParameters. Instead, it validates that
 * the visualization trait that provides FMassRepresentationParameters has been configured
 * for MassIrisReplication. Required values - set them yourself on the visualization
 * trait's Params:
 *
 *   - RepresentationActorManagementClass = UMassNetRepresentationActorManagement (or a
 *     subclass). Required on every net mode. Server: GetOrSpawnActor enables replication
 *     on Mass-spawned actors. Client: GetOrSpawnActor suppresses local spawning so the
 *     network-replicated actor is the only one.
 *
 *   - On NM_Client:
 *       - bForceActorRepresentationForExternalActors = true. The representation processor
 *         switches to actor representation when an external (replicated) actor binds via
 *         UMassAgentComponent; without this flag it would stay at ISM and the actor would
 *         not drive the entity.
 *       - LODRepresentation[High/Medium/Low] = StaticMeshInstance, [Off] = None. The
 *         bForce flag above only kicks in when an external actor is bound - unbound
 *         entities need an ISM baseline.
 *
 *   - On NM_DedicatedServer / NM_ListenServer: leave LODRepresentation at the
 *     visualization trait's normal setting (typically HighResActor at LOD 0) so the
 *     replication actor actually spawns. Per-role LOD divergence requires per-role
 *     entity configs since FMassRepresentationParameters is a single const shared
 *     fragment.
 *
 * Designer recipe:
 *   1. A visualization trait that provides FMassRepresentationParameters (e.g.
 *      UMassDistanceVisualizationTrait) - placed BEFORE this trait in the trait list,
 *      configured per the requirements above.
 *   2. UMassNetActorReplicationTrait.
 *
 * If you only need fragment replication (no actor binding) - for ISM-only entities that
 * never spawn a representation actor - use the base UMassNetReplicationTrait directly
 * instead of this subclass. That path lives in the MassIrisReplication core plugin and
 * has no dependency on MassReplication / MassActors / MassRepresentation.
 *
 * @see UMassNetReplicationTrait, UMassNetRepresentationActorManagement
 */
UCLASS(MinimalAPI, meta = (DisplayName = "MassIrisReplication Actor Replication"))
class UMassNetActorReplicationTrait : public UMassNetReplicationTrait
{
	GENERATED_BODY()

protected:
	UE_API virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
	UE_API virtual bool ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
		, FAdditionalTraitRequirements& OutTraitRequirements) const override;
};

#undef UE_API
