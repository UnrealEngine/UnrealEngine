// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsRepresentationActorManagement.h"
#include "InstancedActorsData.h"
#include "InstancedActorsSubsystem.h"
#include "InstancedActorsSettingsTypes.h"
#include "InstancedActorsVisualizationProcessor.h"
#include "Delegates/Delegate.h"
#include "MassEntitySubsystem.h"
#include "MassActorSpawnerSubsystem.h"
#include "MassActorSubsystem.h"
#include "Mass/CommandBuffer.h"
#include "Mass/CommandBufferPool.h"
#include "Mass/Commands.h"
#include "Mass/EntityView.h"
#include "MassRepresentationTypes.h"
#include "MassCommonFragments.h"
#include "MassRepresentationSubsystem.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationProcessor.h"
#include "MassStationaryISMSwitcherProcessor.h"
#include "Mass/Debugger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InstancedActorsRepresentationActorManagement)


EMassActorSpawnRequestAction UInstancedActorsRepresentationActorManagement::OnPostActorSpawn(const FMassActorSpawnRequestHandle& SpawnRequestHandle
	, FConstStructView SpawnRequest, TSharedRef<FMassEntityManager> EntityManager) const
{
	const EMassActorSpawnRequestAction ResultAction = Super::OnPostActorSpawn(SpawnRequestHandle, SpawnRequest, EntityManager);

	if (ResultAction == EMassActorSpawnRequestAction::Keep)
	{
		const FMassActorSpawnRequest& MassActorSpawnRequest = SpawnRequest.Get<const FMassActorSpawnRequest>();
		if (AActor* Actor = Cast<AActor>(MassActorSpawnRequest.SpawnedActor))
		{
			if (USceneComponent* RootComponent = Actor->GetRootComponent())
			{
				RootComponent->TransformUpdated.AddUObject(this, &UInstancedActorsRepresentationActorManagement::OnSpawnedActorMoved, MassActorSpawnRequest.MassAgent);
			}
		}

		// Allow settings to turn off damage for this actor.
		UInstancedActorsSubsystem& InstancedActorSubsystem = UInstancedActorsSubsystem::GetChecked(MassActorSpawnRequest.SpawnedActor);
		FSharedStruct SharedSettings = InstancedActorSubsystem.GetOrCompileSettingsForActorClass(MassActorSpawnRequest.SpawnedActor->GetClass());
		const FInstancedActorsSettings* Settings = SharedSettings.GetPtr<FInstancedActorsSettings>();
		if (Settings && Settings->bOverride_bCanBeDamaged)
		{
			MassActorSpawnRequest.SpawnedActor->SetCanBeDamaged(Settings->bCanBeDamaged);
		}
	}
		
	return ResultAction;
}

void UInstancedActorsRepresentationActorManagement::SetActorEnabled(const EMassActorEnabledType EnabledType, AActor& Actor, const int32 EntityIdx, FMassCommandBuffer& CommandBuffer) const
{
	// On clients, we don't want to mess with Actors at all, deferring to server replication.
	// @todo Ultimately this actually shouldn't be called at all, as clients shouldn't even be trying to switch from Actor to ISMC LOD.
	//       Rather, we should be forcing Actor LOD whilst we have an actor present on the client and only switch to ISMC without one.
	if (!Actor.HasAuthority())
	{
		return;
	}

	if (EnabledType != EMassActorEnabledType::Disabled)
	{
		if (Actor.GetActorEnableCollision())
		{
			// Deferring this as there is a callback internally that could end up doing things outside of the game thread and will fire checks(Chaos mostly)
			CommandBuffer.PushCommand<FMassDeferredSetCommand>([WeakActor = TWeakObjectPtr<AActor>(&Actor)](FMassEntityManager&)
				{
					if (AActor* ActorPtr = WeakActor.Get())
					{
						ActorPtr->SetActorEnableCollision(true);
					}
				});
		}

		// mz@todo IA: reconsider for generic use, should probably be configurable.
		// Don't call Super::SetActorEnabled when enabling, to skip default implementation of enabling tick which we don't want to do
	}
	else
	{
		Super::SetActorEnabled(EnabledType, Actor, EntityIdx, CommandBuffer);
	}
}

void UInstancedActorsRepresentationActorManagement::TeleportActor(const FTransform& Transform, AActor& Actor, FMassCommandBuffer& CommandBuffer) const
{
	// On clients, the replicated actors transform will be slightly different to the pure Mass instance transform, due to net quantization.
	// Importantly, this is enough to trigger a transform update in Super::TeleportActor when it's called from UMassRepresentationProcessor::UpdateRepresentation
	// which can liven physics and such, so we simply skip this here, assuming the authoritative transform is correct enough.
	if (!Actor.HasAuthority())
	{
#if DO_CHECK
		ensureMsgf(LIKELY(Actor.GetTransform().Equals(Transform, 5.0f)), TEXT("Replicated instanced actor (%s) transform has an unexpectedly large difference to it's cooked instance transform"), *Actor.GetPathName());
#endif
		return;
	}

	Super::TeleportActor(Transform, Actor, CommandBuffer);
}

void UInstancedActorsRepresentationActorManagement::OnActorUnlinked(AActor& Actor)
{
	// Disconnect from delegates we subscribed to in OnPostActorSpawn
	if (USceneComponent* RootComponent = Actor.GetRootComponent())
	{
		RootComponent->TransformUpdated.RemoveAll(this);
	}
}

void UInstancedActorsRepresentationActorManagement::OnSpawnedActorDestroyed(AActor& DestroyedActor, FMassEntityHandle EntityHandle) const
{
	UWorld* World = DestroyedActor.GetWorld();
	if (ensure(World))
	{
		UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
		if (ensure(EntitySubsystem))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			if (ensureMsgf(EntityManager.IsEntityActive(EntityHandle), TEXT("Received player-instigated destruction event for an invalid entity")))
			{
				UInstancedActorsData* InstanceData = UInstancedActorsData::GetInstanceDataForEntity(EntityManager, EntityHandle);
				if (ensure(InstanceData))
				{
					InstanceData->OnInstancedActorDestroyed(DestroyedActor, EntityHandle);
				}
			}
		}
	}
}

void UInstancedActorsRepresentationActorManagement::OnSpawnedActorMoved(USceneComponent* MovedActorRootComponent, EUpdateTransformFlags TransformUpdateFlags, ETeleportType TeleportType, FMassEntityHandle EntityHandle) const
{
	check(IsValid(MovedActorRootComponent));

	AActor* MovedActor = MovedActorRootComponent->GetOwner();
	UWorld* World = MovedActor->GetWorld();
	if (ensure(World))
	{
		UMassEntitySubsystem* EntitySubsystem = World->GetSubsystem<UMassEntitySubsystem>();
		if (ensure(EntitySubsystem))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			if (ensureMsgf(EntityManager.IsEntityActive(EntityHandle), TEXT("Received actor movement event for an invalid entity")))
			{
				UInstancedActorsData* InstanceData = UInstancedActorsData::GetInstanceDataForEntity(EntityManager, EntityHandle);
				if (ensure(InstanceData))
				{
					InstanceData->OnInstancedActorMoved(*MovedActor, EntityHandle);
				}
			}
		}
	}
}

namespace UE::InstancedActors::Utils
{
	/**
	 * Switches Entity over to its high-res spawned actor: forces High LOD, drops the entity's instance from whichever mesh info was rendering it,
	 * and removes the tags gating FMassStationaryISMSwitcherProcessor and FInstancedActorsVisualizationProcessor
	 * The three steps form one unit: until the tags are gone the ISM switcher still owns this entity, and it would read the flipped
	 * Prev/CurrentRepresentation pair as a switch it has yet to perform and remove the instance a second time
	 * @param RepresentationSubsystem owns the mesh infos the entity's instance is removed from
	 * @param EntityManager the manager owning the viewed entity; the tag removal is structural, so it has to license direct mutation
	 * @param EntityView view on the entity being switched over; invalidated by the tag removal, so it must not be reused afterwards
	 *	Entities lacking the representation fragments are left untouched - a deferred caller's entity can lose them before the flush
	 */
	static void SwitchToHighResActorRepresentation(UMassRepresentationSubsystem& RepresentationSubsystem, FMassEntityManager& EntityManager, const FMassEntityView& EntityView)
	{
		checkf(EntityManager.RequiresDeferredCommands() == false, TEXT("Direct entity mutation below requires the game thread with no Mass processing in flight"));

		FMassRepresentationFragment* Representation = EntityView.GetFragmentDataPtr<FMassRepresentationFragment>();
		FMassRepresentationLODFragment* RepresentationLOD = EntityView.GetFragmentDataPtr<FMassRepresentationLODFragment>();
		if (Representation == nullptr || RepresentationLOD == nullptr)
		{
			return;
		}

		const FMassEntityHandle Entity = EntityView.GetEntity();
		RepresentationLOD->LOD = EMassLOD::High;

		// @todo Duplicated Code could be solved with a "trait" pattern: collect all relevant classes in one declaration per mesh-type and use that
		if (Representation->CurrentRepresentation == EMassRepresentationType::StaticMeshInstance)
		{
			FMassInstancedStaticMeshInfoArrayView ISMInfosView = RepresentationSubsystem.GetMutableInstancedStaticMeshInfos();

			const int32 ISMInfoIndex = Representation->StaticMeshDescHandle.ToIndex();
			if (ensureMsgf(ISMInfosView.IsValidIndex(ISMInfoIndex), TEXT("Invalid handle index %u for ISMInfosView"), ISMInfoIndex))
			{
				FMassInstancedStaticMeshInfo& ISMInfo = ISMInfosView[ISMInfoIndex];

				ISMInfo.RemoveInstance(Entity, Representation->PrevLODSignificance);
				ISMInfo.RemoveInstance(Entity, RepresentationLOD->LODSignificance);
			}
		}
		else if (Representation->CurrentRepresentation == EMassRepresentationType::SkinnedMeshInstance)
		{
			FMassInstancedSkinnedMeshInfoArrayView SkinnedMeshInfosView = RepresentationSubsystem.GetMutableInstancedSkinnedMeshInfos();

			const int32 SkinnedMeshInfoIndex = Representation->SkinnedMeshDescHandle.ToIndex();
			if (ensureMsgf(SkinnedMeshInfosView.IsValidIndex(SkinnedMeshInfoIndex), TEXT("Invalid handle index %u for SkinnedMeshInfosView"), SkinnedMeshInfoIndex))
			{
				FMassInstancedSkinnedMeshInfo& SkinnedMeshInfo = SkinnedMeshInfosView[SkinnedMeshInfoIndex];

				SkinnedMeshInfo.RemoveInstance(Entity, Representation->PrevLODSignificance);
				SkinnedMeshInfo.RemoveInstance(Entity, RepresentationLOD->LODSignificance);
			}
		}

		Representation->PrevRepresentation = Representation->CurrentRepresentation;
		Representation->CurrentRepresentation = EMassRepresentationType::HighResSpawnedActor;

		FMassTagBitSet TagsToRemove = UE::Mass::Utils::ConstructTagBitSet<EMassCommandCheckTime::CompileTimeCheck, FMassStationaryISMSwitcherProcessorTag, FInstancedActorsVisualizationProcessorTag>();
		EntityManager.RemoveCompositionFromEntity(Entity, FMassArchetypeCompositionDescriptor(MoveTemp(TagsToRemove)));
	}
}

AActor* UInstancedActorsRepresentationActorManagement::FindOrInstantlySpawnActor(UMassRepresentationSubsystem& RepresentationSubsystem, FMassEntityManager& EntityManager, FMassEntityView& EntityView)
{
	// the actor spawning below is game-thread-only irrespective of Mass state, and the command buffer only accepts pushes from the thread that created it
	check(IsInGameThread());

	const FTransformFragment& TransformFragment = EntityView.GetFragmentData<FTransformFragment>();
	FMassRepresentationFragment& Representation = EntityView.GetFragmentData<FMassRepresentationFragment>();
	
	AActor* SpawnedActor = GetOrSpawnActor(RepresentationSubsystem, EntityManager, EntityView.GetEntity()
		, TransformFragment.GetTransform(), Representation.HighResTemplateActorIndex, Representation.ActorSpawnRequestHandle
		, /*Priority=*/0);

	if (!SpawnedActor)
	{
		// force spawn
		UMassActorSpawnerSubsystem* ActorSpawnerSubsystem = RepresentationSubsystem.GetActorSpawnerSubsystem();
		check(ActorSpawnerSubsystem);
		const ESpawnRequestStatus RequestResult = ActorSpawnerSubsystem->ProcessSpawnRequest(Representation.ActorSpawnRequestHandle);
		
		if (RequestResult == ESpawnRequestStatus::Failed || RequestResult == ESpawnRequestStatus::Succeeded)
		{
			if (RequestResult == ESpawnRequestStatus::Succeeded)
			{
				FMassActorSpawnRequest& SpawnRequest = ActorSpawnerSubsystem->GetMutableSpawnRequest<FMassActorSpawnRequest>(Representation.ActorSpawnRequestHandle);
				SpawnedActor = SpawnRequest.SpawnedActor;
				ensureMsgf(ActorSpawnerSubsystem->RemoveActorSpawnRequest(Representation.ActorSpawnRequestHandle), TEXT("Unable to remove a valid spawn request"));
			}
			
			Representation.ActorSpawnRequestHandle.Invalidate();
		}
	}

	if (SpawnedActor)
	{
		if (EntityManager.RequiresDeferredCommands())
		{
			const FMassEntityHandle Entity = EntityView.GetEntity();

			// One command rather than one per step, since a half-applied switch is a double-remove of the mesh instance
			// It goes through a pooled buffer rather than straight onto EntityManager.Defer(), whose unlocked push would race the worker threads merging finished processor tasks into that same buffer
			// AppendCommands lands it there under the lock those merges take. The command is still unordered against whatever the processor this call arrived from has pending for Entity.
			UE::Mass::FCommandBufferPool::FScopedCommandBuffer ScopedCommandBuffer(EntityManager.GetCommandBufferPool());
			ScopedCommandBuffer.GetCommandBuffer()->PushCommand<FMassDeferredChangeCompositionCommand>(
				[Entity, WeakRepresentationSubsystem = TWeakObjectPtr<UMassRepresentationSubsystem>(&RepresentationSubsystem)](FMassEntityManager& Manager)
				{
					UMassRepresentationSubsystem* Subsystem = WeakRepresentationSubsystem.Get();
					// both the entity and the subsystem can go away between the push and the flush
					if (Subsystem == nullptr || Manager.IsEntityActive(Entity) == false)
					{
						return;
					}

					const FMassEntityView DeferredEntityView(Manager, Entity);
					// the representation processors can release the actor again while this command waits for the flush,
					// and committing HighResSpawnedActor then would strand the entity in a representation it has no actor for
					const FMassActorFragment* ActorFragment = DeferredEntityView.GetFragmentDataPtr<FMassActorFragment>();
					if (ActorFragment == nullptr || ActorFragment->IsValid() == false)
					{
						return;
					}

					UE::InstancedActors::Utils::SwitchToHighResActorRepresentation(*Subsystem, Manager, DeferredEntityView);
				});

			EntityManager.AppendCommands(ScopedCommandBuffer.GetCommandBuffer());
		}
		else
		{
			UE::InstancedActors::Utils::SwitchToHighResActorRepresentation(RepresentationSubsystem, EntityManager, EntityView);
		}
	}

	return SpawnedActor;
}
