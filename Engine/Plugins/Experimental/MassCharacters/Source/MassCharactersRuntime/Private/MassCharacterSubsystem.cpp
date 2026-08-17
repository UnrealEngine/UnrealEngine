// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCharacterSubsystem.h"
#include "MassWorldUtils.h"

#include "MassCharacterTypes.h"
#include "Misc/DataValidation.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemDelegates.h"
#include "MassActorSubsystem.h"
#include "MassAgentComponent.h"
#include "MassCharacterBubble.h"
#include "MassCharacterCVarRegistry.h"
#include "MassCharacterGridFilter.h"
#include "MassCharacterSettings.h"
#include "MassCharacterVisualizationHandler.h"
#include "MassEntityConfigAsset.h"
#include "MassNetClientSubsystem.h"
#include "MassNetProxy.h"
#include "MassNetServerSubsystem.h"
#include "MassNetworkFragments.h"
#include "MassReplicationSubsystem.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationSubsystem.h"
#include "MassSimulationSubsystem.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"

// Register the FMassSystem wrapper so Mass processor subsystem requirements resolve to it.
UE_DEFINE_MASS_SUBSYSTEM_WRAPPER(UMassCharacterSubsystem, FMassSystem_MassCharacterSubsystem);

DEFINE_LOG_CATEGORY(LogMassCharacters);

const TArray<UMassCharacterSubsystem::FPawnReplicationUpdateInfo>& UMassCharacterSubsystem::GetPendingPawnReplicationUpdateInfos()
{
	return PendingPawnReplicationUpdateInfos;
}

void UMassCharacterSubsystem::ClearPendingPawnReplicationUpdateInfos()
{
	PendingPawnReplicationUpdateInfos.Reset();
}

void UMassCharacterSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	UWorld* World = GetWorld();
	check(World);
	EntityManager = UE::Mass::Utils::GetEntityManagerChecked(*World).AsShared();
	
	SpawnerSystem = Collection.InitializeDependency<UMassSpawnerSubsystem>();
	SimulationSystem = Collection.InitializeDependency<UMassSimulationSubsystem>();
	
	SimulationSystem->GetOnProcessingPhaseStarted(EMassProcessingPhase::PrePhysics)
		.AddUObject(this, &ThisClass::OnProcessingPhaseStarted, EMassProcessingPhase::PrePhysics);
	
	HandleLateCreation();
	
	OverrideSubsystemTraits<UMassCharacterSubsystem>(Collection);
}

void UMassCharacterSubsystem::PostInitialize()
{
	Super::PostInitialize();

	UWorld* World = GetWorld();
	UMassReplicationSubsystem* ReplicationSubsystem = UWorld::GetSubsystem<UMassReplicationSubsystem>(World);

	check(ReplicationSubsystem);
	ReplicationSubsystem->RegisterBubbleInfoClass(AMassCharacterClientBubbleInfo::StaticClass());

	for (const TSoftObjectPtr<UMassEntityConfigAsset>& CharacterEntityConfig : GetDefault<UMassCharacterSettings>()->CharacterEntityConfigsToRegister)
	{
		if (UMassEntityConfigAsset* ResolvedEntityConfig = CharacterEntityConfig.LoadSynchronous())
		{
			// GetOrCreateEntityTemplate actually registers our template ID which is needed for replication to work.
			// Unused variable with return value is here to suppress IDE warnings about unused return value.
			const FMassEntityTemplate& EntityTemplate = ResolvedEntityConfig->GetOrCreateEntityTemplate(*World);
		}
	}

}

void UMassCharacterSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// Subscribe to the MassIrisReplication proxy lifecycle so NetIDs flow between the server entity and
	// its client proxy entity. The server subsystem exists on server/listen worlds, the client subsystem
	// on worlds that receive proxies (a listen server has both).
	if (UMassNetServerSubsystem* ServerSubsystem = UWorld::GetSubsystem<UMassNetServerSubsystem>(&InWorld))
	{
		ServerProxyAllocatedHandle = ServerSubsystem->OnServerProxyAllocated.AddUObject(
			this, &UMassCharacterSubsystem::HandleServerProxyAllocated);
	}
	if (UMassNetClientSubsystem* ClientSubsystem = UWorld::GetSubsystem<UMassNetClientSubsystem>(&InWorld))
	{
		ClientProxyAttachedHandle = ClientSubsystem->OnClientProxyAttached.AddUObject(
			this, &UMassCharacterSubsystem::HandleClientProxyAttached);
	}
}

void UMassCharacterSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		if (UMassNetServerSubsystem* ServerSubsystem = UWorld::GetSubsystem<UMassNetServerSubsystem>(World))
		{
			ServerSubsystem->OnServerProxyAllocated.Remove(ServerProxyAllocatedHandle);
		}
		if (UMassNetClientSubsystem* ClientSubsystem = UWorld::GetSubsystem<UMassNetClientSubsystem>(World))
		{
			ClientSubsystem->OnClientProxyAttached.Remove(ClientProxyAttachedHandle);
		}
	}

	UnsubscribeFromReplicationSystem();
	// The flag is meaningless past teardown, no processor will consume it.
	bFullResetPending = false;

	ClientConfigs.Reset();
	PendingReplicationInit.Reset();

	Super::Deinitialize();
}

void UMassCharacterSubsystem::HandleServerProxyAllocated(FMassEntityHandle EntityHandle, UMassNetGenericProxy* Proxy)
{
	// Fires from inside the registration processor's ForEachEntityChunk (read-only entity access only).
	// Writing Proxy->EntityNetID is a UObject write and safe here; the core factory serializes it into
	// the creation header for the client.
	if (Proxy == nullptr || !EntityManager.IsValid())
	{
		return;
	}

	const FMassNetworkIDFragment* NetIDFragment = EntityManager->GetFragmentDataPtr<FMassNetworkIDFragment>(EntityHandle);
	if (NetIDFragment != nullptr && NetIDFragment->NetID.IsValid())
	{
		Proxy->EntityNetID = NetIDFragment->NetID;
	}
	else
	{
		// The NetID is assigned by UMassNetworkIDFragmentInitializer before the proxy is allocated. Proxy
		// allocation fires once per entity with no retry, so a miss here permanently leaves the client
		// entity's NetID unbound and its pawn/entity correlation unresolved; warn so a future ordering
		// regression is visible rather than silent.
		UE_LOGF(LogMassCharacters, Warning, "MassCharacter proxy allocated before its FMassNetworkIDFragment NetID was assigned (entity %d); client pawn correlation will not resolve for this entity.", EntityHandle.Index);
	}
}

void UMassCharacterSubsystem::HandleClientProxyAttached(UMassNetGenericProxy* Proxy)
{
	// Proxy->EntityNetID is populated from the creation header before this fires, so it is valid to read
	// even though Iris has not yet applied the initial replicated state. Writing it into the client
	// entity's fragment lets the pawn/entity correlation (ReplicatedPawns) resolve.
	if (Proxy == nullptr || !Proxy->EntityNetID.IsValid() || !Proxy->ClientEntityHandle.IsValid() || !EntityManager.IsValid())
	{
		return;
	}

	if (FMassNetworkIDFragment* NetIDFragment = EntityManager->GetFragmentDataPtr<FMassNetworkIDFragment>(Proxy->ClientEntityHandle))
	{
		NetIDFragment->NetID = Proxy->EntityNetID;
	}
}

FMassEntityTemplateID UMassCharacterSubsystem::RegisterCharacterComponent(UMassCharacterComponent* CharacterComponent)
{
	AActor* AgentActor = CharacterComponent->GetOwner();
	check(AgentActor);
	UWorld* World = AgentActor->GetWorld();
	check(World);

	if (World->GetNetMode() >= NM_Client)
	{
		// We only register character entities in the server.
		return FMassEntityTemplateID();
	}

	TObjectPtr<const UMassEntityConfigAsset> EntityConfigAsset = CharacterComponent->EntityConfigAsset;
	if (!EntityConfigAsset)
	{
		UE_LOGF(LogMassCharacters, Error, "Invalid Entity Config Asset for component [%ls]", *GetNameSafe(CharacterComponent));
		return FMassEntityTemplateID();
	}

	const FMassEntityConfig& EntityConfig = EntityConfigAsset->GetConfig();
	const FMassEntityTemplate& EntityTemplate = EntityConfig.GetOrCreateEntityTemplate(*World);
	
	TArray<UMassCharacterComponent*>& AgentQueue = PendingCharacterEntities.FindOrAdd(EntityTemplate.GetTemplateID());
	
	check(AgentQueue.Find(CharacterComponent) == INDEX_NONE);
	AgentQueue.Add(CharacterComponent);

	CharacterComponent->SetPendingEntityCreation();

	return EntityTemplate.GetTemplateID();
}

void UMassCharacterSubsystem::UnregisterCharacterComponent(UMassCharacterComponent* CharacterComponent)
{
	if (CharacterComponent->GetEntityHandle().IsValid())
	{
		// the entity has already been created. Destroy!
		const FMassEntityTemplate* EntityTemplate = nullptr;
		AActor* AgentActor = CharacterComponent->GetOwner();
		UWorld* World = AgentActor ? AgentActor->GetWorld() : nullptr;
		if (ensure(World) && CharacterComponent->EntityConfigAsset)
		{
			const FMassEntityConfig& EntityConfig = CharacterComponent->EntityConfigAsset->GetConfig();
			EntityTemplate = &EntityConfig.GetEntityTemplateChecked(*World);
		}

		FMassEntityHandle Entity = CharacterComponent->GetEntityHandle();
		// Clearing the entity before it become invalid as the clear contains notifications
		CharacterComponent->ClearEntityHandle();

		// Destroy the entity
		if (EntityManager->RequiresDeferredCommands())
		{
			// need to request via command buffer since we can't move entities while processing is happening
			EntityManager->Defer().DestroyEntity(Entity);
		}
		else if (ensure(EntityTemplate))
		{
			SpawnerSystem->DestroyEntities(TArrayView<FMassEntityHandle>(&Entity, 1));
		}
	}
	else if (CharacterComponent->GetCurrentState() == UMassCharacterComponent::EEntityState::EntityPendingCreation)
	{
		// hasn't been registered yet. Just remove it from the queue
		TArray<UMassCharacterComponent*>* AgentQueuePtr = PendingCharacterEntities.Find(CharacterComponent->GetTemplateID());
		if (ensureMsgf(AgentQueuePtr, TEXT("Trying to remove an agent component from initialization queue but there is no queue")))
		{
			ensureMsgf(AgentQueuePtr->Remove(CharacterComponent), TEXT("Trying to remove an agent component from initialization queue it's missing from the queue"));
		}
		
		CharacterComponent->EntityCreationAborted();
	}
}

void UMassCharacterSubsystem::NotifyCharacterComponentReplicated(UMassCharacterComponent* CharacterComponent)
{
	ReplicatedPawns.Add(CharacterComponent->GetNetID(), CharacterComponent);
}

void UMassCharacterSubsystem::NotifyCharacterComponentDestroyed(const UMassCharacterComponent* CharacterComponent)
{
	ReplicatedPawns.Remove(CharacterComponent->GetNetID());
}

void UMassCharacterSubsystem::SetLocalVisualizationDisabledForEntity(FMassNetworkID EntityNetID, bool bDisabled)
{
	if (!EntityNetID.IsValid())
	{
		return;
	}

	if (bDisabled)
	{
		LocallyDisabledVisualizations.Add(EntityNetID);
	}
	else
	{
		LocallyDisabledVisualizations.Remove(EntityNetID);
	}
}

bool UMassCharacterSubsystem::IsLocalVisualizationDisabledForEntity(FMassNetworkID EntityNetID) const
{
	return LocallyDisabledVisualizations.Contains(EntityNetID);
}

bool UMassCharacterSubsystem::IsPawnLocallySpawnedForEntity(FMassNetworkID EntityNetID) const
{
	QUICK_SCOPE_CYCLE_COUNTER(IsPawnLocallySpawnedForEntity)

	const TWeakObjectPtr<UMassCharacterComponent>* ComponentPtr = ReplicatedPawns.Find(EntityNetID);
	return ComponentPtr && ComponentPtr->IsValid();
}

bool UMassCharacterSubsystem::IsPawnVisualizationReadyForEntity(FMassNetworkID EntityNetID) const
{
	if (!IsPawnLocallySpawnedForEntity(EntityNetID))
	{
		return false;
	}

	TWeakObjectPtr<UMassCharacterComponent> CharacterComponent = ReplicatedPawns.FindChecked(EntityNetID);
	if (!CharacterComponent->UpdateCosmeticsReadyState()) 
	{
		return false;
	}

	return true;
}

void UMassCharacterSubsystem::SetPawnVisualizationEnabledForEntity(FMassNetworkID EntityNetID, bool bVisible)
{
	if (!IsPawnVisualizationReadyForEntity(EntityNetID))
	{
		return;
	}

	TWeakObjectPtr<UMassCharacterComponent> CharacterComponent = ReplicatedPawns.FindChecked(EntityNetID);
	CharacterComponent->SetSkeletalMeshVisibility(bVisible ?
		EMassCharacterSkeletalMeshVisibility::Visible :
		EMassCharacterSkeletalMeshVisibility::Hidden);
}

FTransform UMassCharacterSubsystem::GetSpawnedPawnTransformForEntity(FMassNetworkID EntityNetID) const
{
	QUICK_SCOPE_CYCLE_COUNTER(GetSpawnedPawnTransformForEntity)
	
	if (!IsPawnLocallySpawnedForEntity(EntityNetID))
	{
		return FTransform::Identity;
	}

	TWeakObjectPtr<UMassCharacterComponent> CharacterComponent = ReplicatedPawns.FindChecked(EntityNetID);
	if (ACharacter* CharacterOwner = CharacterComponent->GetOwner<ACharacter>())
	{
		QUICK_SCOPE_CYCLE_COUNTER(FixHeight)

		FTransform ActorTransform = CharacterOwner->GetTransform();
		if (const USceneComponent* RootComp = CharacterOwner->GetRootComponent())
		{
			const float HalfHeight = RootComp->Bounds.BoxExtent.Z;
			ActorTransform.AddToTranslation(FVector(0, 0, -HalfHeight));
		}

		return ActorTransform;
	}

	if (CharacterComponent->GetOwner())
	{
		return CharacterComponent->GetOwner()->GetTransform();
	}

	return FTransform::Identity;
}

bool UMassCharacterSubsystem::IsPawnVisualizationEnabledForEntity(FMassNetworkID EntityNetID) const
{
	if (!IsPawnLocallySpawnedForEntity(EntityNetID))
	{
		return false;
	}
	TWeakObjectPtr<UMassCharacterComponent> CharacterComponent = ReplicatedPawns.FindChecked(EntityNetID);
	return CharacterComponent->IsSkeletalMeshVisible();
}

ACharacter* UMassCharacterSubsystem::GetPawnForEntity(FMassNetworkID EntityNetID) const
{
	TWeakObjectPtr<UMassCharacterComponent> ReplicatedComponent = ReplicatedPawns.FindRef(EntityNetID);
	if (!ReplicatedComponent.IsValid())
	{
		return nullptr;
	}

	AActor* Owner = ReplicatedComponent->GetOwner();
	return IsValid(Owner) ? Cast<ACharacter>(Owner) : nullptr;
}

bool UMassCharacterSubsystem::UpdatePawnVisualizationStatus(FMassNetworkID EntityNetID, ACharacter*& OutPawn)
{
	OutPawn = nullptr;

	const TWeakObjectPtr<UMassCharacterComponent>* ComponentPtr = ReplicatedPawns.Find(EntityNetID);
	if (!ComponentPtr || !ComponentPtr->IsValid())
	{
		return false;
	}

	UMassCharacterComponent* CharacterComponent = ComponentPtr->Get();
	const bool bReady = CharacterComponent->UpdateCosmeticsReadyState();

	CharacterComponent->SetSkeletalMeshVisibility(bReady ?
		EMassCharacterSkeletalMeshVisibility::Visible :
		EMassCharacterSkeletalMeshVisibility::Hidden);

	if (!bReady)
	{
		return false;
	}

	AActor* Owner = CharacterComponent->GetOwner();
	OutPawn = IsValid(Owner) ? Cast<ACharacter>(Owner) : nullptr;
	return OutPawn != nullptr;
}

void UMassCharacterSubsystem::OnProcessingPhaseStarted(const float DeltaSeconds, const EMassProcessingPhase Phase)
{
	switch (Phase)
	{
	case EMassProcessingPhase::PrePhysics:
		SyncReplicationSystemSubscription();

		// initialize what needs initialization
		if (PendingCharacterEntities.Num() > 0)
		{
			HandlePendingInitialization();
		}
		break;
	default:
		// unhandled phases, by design, not every phase needs to be handled by the Actor subsystem
		break;
	}
}

void UMassCharacterSubsystem::SyncReplicationSystemSubscription()
{
	// SubscribedReplicationSystem.Get() returns nullptr immediately after destruction: DestroyReplicationSystem
	// calls MarkAsGarbage synchronously on GT, and TWeakObjectPtr also catches slot reuse via the serial bump.
	UReplicationSystem* CurrentRepSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(GetWorld());
	UReplicationSystem* CachedRepSystem = SubscribedReplicationSystem.Get();

	// Invariant: cached pointer and delegate handle move together via Subscribe/Unsubscribe.
	checkSlow(CachedRepSystem == nullptr || ConnectionRemovedHandle.IsValid());

	// Already subscribed to the active ReplicationSystem (common case).
	if (CurrentRepSystem != nullptr && CurrentRepSystem == CachedRepSystem && ConnectionRemovedHandle.IsValid())
	{
		return;
	}

	// Our subscription (if any) is no longer valid against CurrentRepSystem.
	// OR is required: after destroy, CachedRepSystem is null but the handle remains valid.
	if (ConnectionRemovedHandle.IsValid() || CachedRepSystem != nullptr)
	{
		UnsubscribeFromReplicationSystem();
	}

	if (CurrentRepSystem != nullptr)
	{
		SubscribeToReplicationSystem(CurrentRepSystem);
	}
}

void UMassCharacterSubsystem::UnsubscribeFromReplicationSystem()
{
	if (UReplicationSystem* CachedRepSystem = SubscribedReplicationSystem.Get())
	{
		if (ConnectionRemovedHandle.IsValid())
		{
			CachedRepSystem->GetDelegates().OnConnectionRemoved().Remove(ConnectionRemovedHandle);
		}
	}
	ConnectionRemovedHandle.Reset();
	SubscribedReplicationSystem = nullptr;

	// Drop queued state that referenced the old system. Per-entity cleanup is deferred to the
	// processor via bFullResetPending because it requires entity iteration.
	PendingPawnReplicationUpdateInfos.Reset();
	PendingConnectionRemovals.Reset();
	bFullResetPending = true;
}

void UMassCharacterSubsystem::SubscribeToReplicationSystem(UReplicationSystem* RepSystem)
{
	ConnectionRemovedHandle = RepSystem->GetDelegates().OnConnectionRemoved().AddUObject(
		this, &UMassCharacterSubsystem::HandleIrisConnectionRemoved);
	SubscribedReplicationSystem = RepSystem;
}

void UMassCharacterSubsystem::HandleIrisConnectionRemoved(UE::Net::FConnectionHandle ConnectionHandle)
{
	checkf(IsInGameThread(), TEXT("UMassCharacterSubsystem does not support OnConnectionRemoved being fired off the game thread."));

	// No lock on the queues mutated below: the consuming processor is GT-pinned.

	// Per ReplicationSystemDelegates.h, OnConnectionRemoved is parent-only today; guard against future child broadcasts.
	if (!ConnectionHandle.IsParentConnection())
	{
		return;
	}

	const uint32 ConnectionId = ConnectionHandle.GetParentConnectionId();

	// Strip queued replication updates synchronously so the next Iris Filter pass cannot apply them
	// to a fresh connection that recycles the same slot.
	PendingPawnReplicationUpdateInfos.RemoveAll(
		[ConnectionId](const FPawnReplicationUpdateInfo& Info)
		{
			return Info.ConnectionId == ConnectionId;
		});

	// Queue per-entity PawnSpawnTime / OwningConnectionId cleanup for the next processor tick.
	PendingConnectionRemovals.Add(ConnectionId);
}

void UMassCharacterSubsystem::RegisterForIrisFilter(const UMassCharacterComponent* Component, UReplicationSystem* ReplicationSystem) const
{
	if (!Component)
	{
		UE_LOGF(LogMassCharacters, Warning, "RegisterForIrisFilter: Null Component");
		return;
	}
	
	check(ReplicationSystem);
	const UEngineReplicationBridge* Bridge = Cast<UEngineReplicationBridge>(ReplicationSystem->GetReplicationBridge());
	if (Bridge != nullptr)
	{
		const AActor* Owner = Component->GetOwner();
		const UE::Net::FNetRefHandle ReplicatedHandle = Bridge->GetReplicatedRefHandle(Owner);
		if (ReplicatedHandle.IsValid())
		{
			const UE::Net::FNetObjectFilterHandle CharacterFilterHandle = ReplicationSystem->GetFilterHandle(UMassCharacterGridFilter::Name);
			if (ensure(CharacterFilterHandle != UE::Net::InvalidNetObjectFilterHandle))
			{
				ReplicationSystem->SetFilter(ReplicatedHandle, CharacterFilterHandle);
			}
		}
		else
		{
			UE_LOGF(LogMassCharacters, Warning, "RegisterForIrisFilter: ReplicationHandle Invalid (%ls)", *GetNameSafe(Owner));
		}
	}
	else
	{
		UE_LOGF(LogMassCharacters, Warning, "RegisterForIrisFilter: Failed to find Bridge");
	}
}

void UMassCharacterSubsystem::HandlePendingInitialization()
{
	check(EntityManager);
	check(SpawnerSystem);
	check(SimulationSystem);
	check(SimulationSystem->IsDuringMassProcessing() == false);
	
	for (TPair<FMassEntityTemplateID, TArray<UMassCharacterComponent*>>& EntitiesPerTemplateID : PendingCharacterEntities)
	{
		const FMassEntityTemplateID EntityTemplateID = EntitiesPerTemplateID.Key;
		const TSharedRef<FMassEntityTemplate>* EntityTemplatePtr = SpawnerSystem->GetTemplateRegistryInstance().FindTemplateFromTemplateID(EntityTemplateID);
		check(EntityTemplatePtr);
		const FMassEntityTemplate& EntityTemplate = EntityTemplatePtr->Get();
	
		TArray<UMassCharacterComponent*>& CharacterComponents = EntitiesPerTemplateID.Value;
		const int32 NewEntityCount = CharacterComponents.Num();
	
		if (NewEntityCount <= 0)
		{
			// this case is perfectly fine, all agents registered and unregistered before we processed the queue
			continue;
		}
	
		TArray<FMassEntityHandle> Entities;
		{
			TSharedPtr<FMassEntityManager::FEntityCreationContext> CreationContext =
				SpawnerSystem->SpawnEntities(EntityTemplate, NewEntityCount, Entities);
			check(Entities.Num() == NewEntityCount);
			
			if (EntityTemplate.GetObjectFragmentInitializers().Num())
			{
				const TConstArrayView<FMassEntityTemplateData::FObjectFragmentInitializerFunction> ObjectFragmentInitializers = EntityTemplate.GetObjectFragmentInitializers();

				for (int32 CharacterIndex = 0; CharacterIndex < Entities.Num(); ++CharacterIndex)
				{
					FMassEntityView EntityView(EntityTemplate.GetArchetype(), Entities[CharacterIndex]);
				
					AActor* Owner = CharacterComponents[CharacterIndex]->GetOwner();
					check(Owner);
					for (const FMassEntityTemplateData::FObjectFragmentInitializerFunction& Initializer : ObjectFragmentInitializers)
					{
						Initializer(*Owner, EntityView, EMassTranslationDirection::ActorToMass);
					}
				}
			}
			
			// Initialize fragment data
			for (int32 AgentIndex = 0; AgentIndex < Entities.Num(); ++AgentIndex)
			{
				AActor* Owner = CharacterComponents[AgentIndex]->GetOwner();
				
				// Set the MassActorFragment for use by Server Animation Selection, will use the ActorFragment to get the actor for animation data
				FMassActorFragment* ActorFragmentDataPtr = EntityManager->GetFragmentDataPtr<FMassActorFragment>(Entities[AgentIndex]);
				if (ActorFragmentDataPtr)
				{
					ActorFragmentDataPtr->SetAndUpdateHandleMap(Entities[AgentIndex], Owner, /*bInIsOwnedByMass=*/false);
				}

				FMassCharacterInstancedVisualizationParameters* VisualizationParameters = EntityManager->GetConstSharedFragmentDataPtr<FMassCharacterInstancedVisualizationParameters>(Entities[AgentIndex]);
				FMassCharacterVisualizationFragment* VisualizationFragment = EntityManager->GetFragmentDataPtr<FMassCharacterVisualizationFragment>(Entities[AgentIndex]);
				
				// Set the Visualization Key here, this Visualization Data will replicate to Clients for Determining MassRepresentation Info
				if (VisualizationFragment && VisualizationParameters && VisualizationParameters->VisualizationLookupObject.IsValid())
				{
					VisualizationFragment->VisualizationData = VisualizationParameters->VisualizationLookupObject->GetVisualizationDataForActor(Owner);
				}
			}
		}
		
		// Call this outside the CreationContext to make sure NetID is properly set in the NetworkIDFragment before we read it
		for (int32 AgentIndex = 0; AgentIndex < Entities.Num(); ++AgentIndex)
		{
			CharacterComponents[AgentIndex]->SetEntityHandle(Entities[AgentIndex]);
		}
	}

	PendingCharacterEntities.Reset();
}

void UMassCharacterSubsystem::SetPawnReplicatedToConnection(UE::Net::FNetRefHandle NetRefHandle, uint32 ConnectionId, bool bShouldReplicate)
{
	FPawnReplicationUpdateInfo& NewReplicationUpdateInfo = PendingPawnReplicationUpdateInfos.Emplace_GetRef();
	NewReplicationUpdateInfo.NetRefHandle = NetRefHandle;
	NewReplicationUpdateInfo.ConnectionId = ConnectionId;
	NewReplicationUpdateInfo.bShouldReplicate = bShouldReplicate;
}

const TSet<uint32>& UMassCharacterSubsystem::GetPendingConnectionRemovals() const
{
	return PendingConnectionRemovals;
}

void UMassCharacterSubsystem::ClearPendingConnectionRemovals()
{
	PendingConnectionRemovals.Reset();
}

bool UMassCharacterSubsystem::IsFullResetPending() const
{
	return bFullResetPending;
}

void UMassCharacterSubsystem::ClearFullResetPending()
{
	bFullResetPending = false;
}

// ---- UMassCharacterISKMDataAsset deprecated-property migration ----

void UMassCharacterISKMDataAsset::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	if (Ar.IsLoading() && SkinnedAsset_DEPRECATED && Meshes.IsEmpty())
	{
		FMassCharacterISKMMeshEntry& Entry = Meshes.AddDefaulted_GetRef();
		Entry.SkinnedAsset = SkinnedAsset_DEPRECATED;
		Entry.TransformProvider = TransformProvider_DEPRECATED;

		SkinnedAsset_DEPRECATED = nullptr;
		TransformProvider_DEPRECATED = nullptr;
	}
}

// ---- end migration ----

// Single source of truth for the entry to mesh desc mapping, shared by asset validation and the runtime
// build below so the two cannot drift.
static FMassSkinnedMeshInstanceVisualizationMeshDesc MakeMeshDescFromEntry(const FMassCharacterISKMMeshEntry& Entry)
{
	FMassSkinnedMeshInstanceVisualizationMeshDesc MeshDescription;
	MeshDescription.Asset = Entry.SkinnedAsset;
	MeshDescription.TransformProvider = Entry.TransformProvider;
	MeshDescription.bCastShadows = Entry.bCastShadows;
	MeshDescription.LocalTransform = Entry.LocalTransform;
	MeshDescription.MinimumAllowedLOD = Entry.MinimumAllowedLOD;
	MeshDescription.AttachSocketName = Entry.AttachSocketName;
	MeshDescription.AttachParentMeshIndex = Entry.AttachParentMeshIndex;
	MeshDescription.AttachChildBoneName = Entry.AttachChildBoneName;
	MeshDescription.MaterialOverrides = Entry.MaterialOverrides;

	return MeshDescription;
}

#if WITH_EDITOR
EDataValidationResult UMassCharacterISKMDataAsset::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

	// Two entries resolve to the same instanced skinned mesh component when their descs match, so compare
	// descs built the way the runtime builds them rather than a hand-maintained field list. MinimumAllowedLOD
	// is equalised because it is the field being reported on.
	auto SharesComponentIdentity = [](const FMassCharacterISKMMeshEntry& A, const FMassCharacterISKMMeshEntry& B)
		{
			FMassSkinnedMeshInstanceVisualizationMeshDesc DescA = MakeMeshDescFromEntry(A);
			FMassSkinnedMeshInstanceVisualizationMeshDesc DescB = MakeMeshDescFromEntry(B);
			DescA.MinimumAllowedLOD = 0;
			DescB.MinimumAllowedLOD = 0;

			return DescA == DescB;
		};

	for (int32 Idx = 0; Idx < Meshes.Num(); ++Idx)
	{
		const FMassCharacterISKMMeshEntry& Entry = Meshes[Idx];

		if (Entry.SkinnedAsset == nullptr)
		{
			Context.AddError(FText::FromString(FString::Printf(TEXT("Meshes[%d]: SkinnedAsset is null."), Idx)));
			Result = EDataValidationResult::Invalid;
		}

		// ClampMin only constrains the details panel, so already-serialized or procedurally authored
		// values can still be negative. Inert at runtime and normalised out of the desc identity,
		// so this reports authoring intent rather than guarding behaviour. Needs no asset.
		if (Entry.MinimumAllowedLOD < 0)
		{
			Context.AddWarning(FText::FromString(FString::Printf(
				TEXT("Meshes[%d]: MinimumAllowedLOD %d is negative; use 0 to leave the component class default in place."),
				Idx, Entry.MinimumAllowedLOD)));
		}

		if (Entry.SkinnedAsset != nullptr)
		{
			if (Entry.MinimumAllowedLOD > 0)
			{
				// Editor source model count; a cook can strip below this. Runtime clamps regardless.
				const int32 LODNum = Entry.SkinnedAsset->GetLODNum();
				if (Entry.MinimumAllowedLOD >= LODNum)
				{
					Context.AddError(FText::FromString(FString::Printf(
						TEXT("Meshes[%d]: MinimumAllowedLOD %d is out of range; %ls has %d LOD(s), so the highest valid value is %d."),
						Idx, Entry.MinimumAllowedLOD, *GetNameSafe(Entry.SkinnedAsset), LODNum, FMath::Max(0, LODNum - 1))));
					Result = EDataValidationResult::Invalid;
				}

				const USkeletalMesh* SkeletalMesh = Cast<const USkeletalMesh>(Entry.SkinnedAsset);
				if (SkeletalMesh != nullptr && SkeletalMesh->IsNaniteEnabled())
				{
					Context.AddWarning(FText::FromString(FString::Printf(
						TEXT("Meshes[%d]: MinimumAllowedLOD %d does not change the render LOD of %ls, which is ")
						TEXT("Nanite-enabled and selects LOD per cluster, but it still gives this entry its own ")
						TEXT("instanced skinned mesh component. Set it to 0 unless that split is intended."),
						Idx, Entry.MinimumAllowedLOD, *GetNameSafe(Entry.SkinnedAsset))));
				}
			}

			// Runs whatever the value, including the default 0: what matters is that the pair differs, not
			// which side carries the floor. Compared as applied, so a pair differing only below 0 is not
			// reported as a split it does not cause.
			const int32 EntryAppliedLOD = FMath::Max(0, Entry.MinimumAllowedLOD);
			for (int32 OtherIdx = 0; OtherIdx < Idx; ++OtherIdx)
			{
				const FMassCharacterISKMMeshEntry& Other = Meshes[OtherIdx];
				const int32 OtherAppliedLOD = FMath::Max(0, Other.MinimumAllowedLOD);
				if (OtherAppliedLOD != EntryAppliedLOD && SharesComponentIdentity(Other, Entry))
				{
					Context.AddWarning(FText::FromString(FString::Printf(
						TEXT("Meshes[%d] and Meshes[%d] are identical apart from MinimumAllowedLOD (%d vs %d); ")
						TEXT("this forces a second instanced skinned mesh component and prevents the two from instancing together."),
						OtherIdx, Idx, OtherAppliedLOD, EntryAppliedLOD)));
				}
			}
		}

		if (Entry.AttachParentMeshIndex != INDEX_NONE)
		{
			if (!Meshes.IsValidIndex(Entry.AttachParentMeshIndex))
			{
				Context.AddError(FText::FromString(FString::Printf(TEXT("Meshes[%d]: AttachParentMeshIndex %d is out of range (Meshes has %d entries)."),
					Idx, Entry.AttachParentMeshIndex, Meshes.Num())));
				Result = EDataValidationResult::Invalid;
			}
			else if (Entry.AttachParentMeshIndex == Idx)
			{
				Context.AddError(FText::FromString(FString::Printf(TEXT("Meshes[%d]: AttachParentMeshIndex references itself."), Idx)));
				Result = EDataValidationResult::Invalid;
			}
			else
			{
				// Walk the parent chain to detect cycles (A->B->C->A)
				int32 Current = Entry.AttachParentMeshIndex;
				for (int32 Step = 0; Step < Meshes.Num(); ++Step)
				{
					if (Current == INDEX_NONE || !Meshes.IsValidIndex(Current))
					{
						break;
					}
					Current = Meshes[Current].AttachParentMeshIndex;
					if (Current == Idx)
					{
						Context.AddError(FText::FromString(FString::Printf(TEXT("Meshes[%d]: Circular attachment chain detected."), Idx)));
						Result = EDataValidationResult::Invalid;
						break;
					}
				}
			}

			if (Entry.AttachSocketName == NAME_None)
			{
				Context.AddError(FText::FromString(FString::Printf(TEXT("Meshes[%d]: AttachParentMeshIndex is set but AttachSocketName is None."), Idx)));
				Result = EDataValidationResult::Invalid;
			}
		}
	}

	return Result;
}
#endif // WITH_EDITOR

bool UMassCharacterSubsystem::MakeSkinnedMeshVisualizationDescFromDataAsset(const UMassCharacterISKMDataAsset* InDataAsset, FSkinnedMeshInstanceVisualizationDesc& OutDesc)
{
	if (!IsValid(InDataAsset))
	{
		UE_LOGF(LogMassCharacters, Warning, "MakeSkinnedMeshVisualizationDescFromDataAsset: Invalid data asset provided");
		return false;
	}

	const TArray<FMassCharacterISKMMeshEntry>& MeshEntries = InDataAsset->GetMeshEntries();
	if (MeshEntries.IsEmpty())
	{
		UE_LOGF(LogMassCharacters, Warning, "MakeSkinnedMeshVisualizationDescFromDataAsset: No mesh entries in %ls", *GetNameSafe(InDataAsset));
		return false;
	}

	// AttachParentMeshIndex values reference positions in the MeshEntries array. Skipping
	// invalid entries would compact the output and corrupt those indices. Basic validation
	// here (null, range, self-ref); full cycle detection is done by IsDataValid at save time.
	for (int32 Idx = 0; Idx < MeshEntries.Num(); ++Idx)
	{
		const FMassCharacterISKMMeshEntry& Entry = MeshEntries[Idx];

		if (Entry.SkinnedAsset == nullptr)
		{
			UE_LOGF(LogMassCharacters, Error, "MakeSkinnedMeshVisualizationDescFromDataAsset: Null SkinnedAsset at Meshes[%d] in %ls, rejecting asset",
				Idx, *GetNameSafe(InDataAsset));
			return false;
		}

		if (Entry.AttachParentMeshIndex != INDEX_NONE)
		{
			if (!MeshEntries.IsValidIndex(Entry.AttachParentMeshIndex))
			{
				UE_LOGF(LogMassCharacters, Error, "MakeSkinnedMeshVisualizationDescFromDataAsset: Meshes[%d] AttachParentMeshIndex %d is out of range in %ls, rejecting asset",
					Idx, Entry.AttachParentMeshIndex, *GetNameSafe(InDataAsset));
				return false;
			}
			if (Entry.AttachParentMeshIndex == Idx)
			{
				UE_LOGF(LogMassCharacters, Error, "MakeSkinnedMeshVisualizationDescFromDataAsset: Meshes[%d] AttachParentMeshIndex references itself in %ls, rejecting asset",
					Idx, *GetNameSafe(InDataAsset));
				return false;
			}
		}
	}

	for (const FMassCharacterISKMMeshEntry& Entry : MeshEntries)
	{
		OutDesc.Meshes.Add(MakeMeshDescFromEntry(Entry));
	}

	OutDesc.TransformOffset = InDataAsset->GetLocalVisualizationTransform();
	OutDesc.bUseTransformOffset = true;

	return true;
}

void UMassCharacterSubsystem::SetClientConfig(APlayerController* PC, FName CVarPrefix, const FMassCharacterClientConfig& Config)
{
	if (PC == nullptr)
	{
		return;
	}

	FMassCharacterClientConfigBindings Bindings;
	if (!FMassCharacterCVarRegistry::TryGetBindings(CVarPrefix, Bindings))
	{
		// No bindings registered for this prefix means a malicious or stale client. Drop the entry.
		UE_LOGF(LogMassCharacters, Warning, "SetClientConfig from %ls: prefix '%ls' is not registered; dropping payload.",
			*GetNameSafe(PC), *CVarPrefix.ToString());
		return;
	}

	FMassCharacterClientConfig Clamped = Config;
	FMassCharacterCVarRegistry::ClampToBindings(CVarPrefix, Clamped);

	const TWeakObjectPtr<APlayerController> Key(PC);

	// Opportunistic prune of GC'd PC entries. Runs on the write path (cvar-change frequency) instead
	// of every tick so the cost amortizes against actual writes rather than the processor cadence.
	for (auto It = ClientConfigs.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = PendingReplicationInit.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	// OFF->ON edge on bOptedIn arms the pending-replication-init flush.
	bool bPreviousOptedIn = false;
	if (TMap<FName, FMassCharacterClientConfig>* InnerMap = ClientConfigs.Find(Key))
	{
		if (FMassCharacterClientConfig* ExistingPrefixConfig = InnerMap->Find(CVarPrefix))
		{
			bPreviousOptedIn = ExistingPrefixConfig->bOptedIn;
		}
	}

	if (!bPreviousOptedIn && Clamped.bOptedIn)
	{
		PendingReplicationInit.FindOrAdd(Key).Add(CVarPrefix);
	}

	ClientConfigs.FindOrAdd(Key).FindOrAdd(CVarPrefix) = Clamped;
}

bool UMassCharacterSubsystem::TryGetClientConfig(const APlayerController* PC, FName CVarPrefix, FMassCharacterClientConfig& OutConfig) const
{
	if (PC == nullptr)
	{
		return false;
	}
	const TWeakObjectPtr<APlayerController> Key(const_cast<APlayerController*>(PC));
	const TMap<FName, FMassCharacterClientConfig>* InnerMap = ClientConfigs.Find(Key);
	if (InnerMap == nullptr)
	{
		return false;
	}
	const FMassCharacterClientConfig* Found = InnerMap->Find(CVarPrefix);
	if (Found == nullptr)
	{
		return false;
	}
	OutConfig = *Found;
	return true;
}

bool UMassCharacterSubsystem::ConsumePendingReplicationInit(APlayerController* PC, FName CVarPrefix)
{
	if (PC == nullptr)
	{
		return false;
	}
	const TWeakObjectPtr<APlayerController> Key(PC);
	TSet<FName>* Prefixes = PendingReplicationInit.Find(Key);
	if (Prefixes == nullptr)
	{
		return false;
	}
	const bool bWasPending = Prefixes->Remove(CVarPrefix) > 0;
	if (Prefixes->IsEmpty())
	{
		PendingReplicationInit.Remove(Key);
	}
	return bWasPending;
}


