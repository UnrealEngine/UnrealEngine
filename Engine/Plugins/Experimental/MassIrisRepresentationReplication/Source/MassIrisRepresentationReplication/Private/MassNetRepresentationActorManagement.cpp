// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetRepresentationActorManagement.h"
#include "MassNetTypes.h"
#include "Mass/EntityManager.h"
#include "MassRepresentationTypes.h"
#include "MassActorSpawnerSubsystem.h"
#include "MassAgentComponent.h"
#include "Engine/World.h"
#include "MassIrisReplication/Public/MassNetTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetRepresentationActorManagement)

AActor* UMassNetRepresentationActorManagement::GetOrSpawnActor(
	UMassRepresentationSubsystem& RepresentationSubsystem
	, FMassEntityManager& EntityManager
	, const FMassEntityHandle MassAgent
	, const FTransform& Transform
	, const int16 TemplateActorIndex
	, FMassActorSpawnRequestHandle& InOutSpawnRequestHandle
	, const float Priority) const
{
	const UWorld* World = EntityManager.GetWorld();
	if (World && World->IsNetMode(NM_Client))
	{
		// Client: actors arrive via replication, not local spawning.
		return nullptr;
	}

	AActor* Actor = Super::GetOrSpawnActor(RepresentationSubsystem, EntityManager, MassAgent, Transform
		, TemplateActorIndex, InOutSpawnRequestHandle, Priority);

	// Gate the diagnostic on Verbose so FindComponentByClass (O(component list)) doesn't
	// run for every successful spawn in shipping.
	if (Actor && UE_LOG_ACTIVE(LogMassIrisReplication, Verbose))
	{
		uint32 AgentNetID = 0;
		if (UMassAgentComponent* AgentComp = Actor->FindComponentByClass<UMassAgentComponent>())
		{
			AgentNetID = AgentComp->GetNetID().IsValid() ? AgentComp->GetNetID().GetValue() : 0;
		}
		UE_LOGF(LogMassIrisReplication, Verbose
			, "[ActorMgmt] GetOrSpawnActor: Actor=%ls Entity=[%ls] HasAuth=%d IsReplicated=%d AgentNetID=%u"
			, *Actor->GetName(), *MassAgent.DebugGetDescription()
			, Actor->HasAuthority(), Actor->GetIsReplicated(), AgentNetID);
	}

	// SetReplicates(true) lives in OnPostActorSpawn (the single point that fires once per
	// spawned actor).

	return Actor;
}

void UMassNetRepresentationActorManagement::SetActorEnabled(
	const EMassActorEnabledType EnabledType, AActor& Actor, const int32 EntityIdx, FMassCommandBuffer& CommandBuffer) const
{
	// On clients, don't mess with replicated actors - defer to server authority.
	// Specifically: don't disable/destroy actors that the server manages.
	if (!Actor.HasAuthority())
	{
		UE_LOGF(LogMassIrisReplication, Verbose
			, "UMassNetRepresentationActorManagement::SetActorEnabled: Skipped %s on non-authoritative actor %ls"
			, EnabledType == EMassActorEnabledType::Disabled ? "Disable" : "Enable"
			, *Actor.GetName());
		return;
	}

	Super::SetActorEnabled(EnabledType, Actor, EntityIdx, CommandBuffer);
}

void UMassNetRepresentationActorManagement::TeleportActor(
	const FTransform& Transform, AActor& Actor, FMassCommandBuffer& CommandBuffer) const
{
	// On clients, the replicated actor's transform is authoritative from the server.
	// Skip teleport to avoid fighting with replication and triggering physics updates.
	if (!Actor.HasAuthority())
	{
		return;
	}

	Super::TeleportActor(Transform, Actor, CommandBuffer);
}

EMassActorSpawnRequestAction UMassNetRepresentationActorManagement::OnPostActorSpawn(
	const FMassActorSpawnRequestHandle& SpawnRequestHandle, FConstStructView SpawnRequest
	, TSharedRef<FMassEntityManager> EntityManager) const
{
	const FMassActorSpawnRequest& Request = SpawnRequest.Get<const FMassActorSpawnRequest>();
	AActor* SpawnedActor = Request.SpawnedActor;

	if (SpawnedActor && SpawnedActor->HasAuthority())
	{
		// Enable replication so the actor replicates to clients via Iris.
		// Mass-spawned actors have bReplicates=false in the CDO. Since BeginPlay already
		// ran with bReplicates=false, Iris didn't auto-register. Calling SetReplicates(true)
		// here triggers StartReplicatingActor cleanly - no double-registration.
		if (!SpawnedActor->GetIsReplicated())
		{
			SpawnedActor->SetReplicates(true);
			UE_LOGF(LogMassIrisReplication, Log
				, "[ActorMgmt] OnPostActorSpawn: Enabled replication on %ls for entity [%ls]"
				, *SpawnedActor->GetName(), *Request.MassAgent.DebugGetDescription());
		}

		// NetID is already set: MassActorSpawnerSubsystem calls SetPuppetHandle on the
		// UMassAgentComponent, which reads FMassNetworkIDFragment::NetID from the entity
		// in SetEntityHandleInternal. When the actor replicates to the client, OnRep_NetID
		// fires and triggers actor-entity binding via MassAgentSubsystem.
	}

	return Super::OnPostActorSpawn(SpawnRequestHandle, SpawnRequest, EntityManager);
}
