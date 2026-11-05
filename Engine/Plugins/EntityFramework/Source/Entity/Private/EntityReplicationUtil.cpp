// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityReplicationUtil.h"

#include "Entity.h"
#include "NetComponentFactory.h"
#include "NetEntityFactory.h"
#include "ReplicationEntityComponent.h"
#include "TransformEntityComponent.h"

#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"

#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/NetObjectFactoryRegistry.h"

#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"

#include "Net/Core/NetHandle/NetHandleManager.h"
#include "Net/Core/PushModel/PushModel.h"

#include "UObject/Class.h"
#include "UObject/CoreNet.h"
#include "UObject/CoreNetTypes.h"
#include "UObject/UnrealType.h"

#include "VerseVM/VVMVerseClass.h"

namespace UE::Net::Private
{

static const FLazyName SceneGraphParentRelevancyFilterName("SceneGraphParentRelevancyFilterName");

static bool bForceAddDependentObjectForCreationDependency = false;
static FAutoConsoleVariableRef CVarForceAddDependentObjectForCreationDependency(
	TEXT("Entity.Net.ForceAddDependentObjectForCreationDependency"),
	bForceAddDependentObjectForCreationDependency,
	TEXT("If set, object with creation dependency will add itself as an DependentObject of the root."),
	ECVF_Default);

// Temp rollback cvar
static bool bAddCreationDependencyToStableRootParent = true;
static FAutoConsoleVariableRef CVarAddCreationDependencyToStableRootParent(
	TEXT("Entity.Net.AddCreationDependencyToStableRootParent"),
	bAddCreationDependencyToStableRootParent,
	TEXT("Set to false to go back to the previous behavior or not adding a creation dependency between stable roots and their children."),
	ECVF_Default);

static bool bAllowAsyncStopReplication = false;
static FAutoConsoleVariableRef CVarAllowAsyncStopReplication(
	TEXT("Entity.Net.AllowAsyncStopReplication"),
	bAllowAsyncStopReplication,
	TEXT("When true, we use async stopreplication which will allow resuming replication of a NetObject pending end replication if StartReplication is called before end replication has been confirmed by all clients."),
	ECVF_Default);

static bool bMakeVerseComponentPropertiesPushModel = true;
static FAutoConsoleVariableRef CVarMakeVerseComponentPropertiesPushModel(
	TEXT("Entity.Net.MakeVerseComponentPropertiesPushModel"),
	bMakeVerseComponentPropertiesPushModel,
	TEXT("If true, components that call MakeLifetimePropertiesPushBased register their replicated properties, and those of their generated subclasses, push-based. Read when replication descriptors are built."),
	ECVF_Default);

// Temp kill-switch CVar
static bool bAllowServerFrameStamp = true;
static FAutoConsoleVariableRef CVarAllowServerFrameStamp(
	TEXT("SceneGraph.Transform.AllowServerFrameStamp"),
	bAllowServerFrameStamp,
	TEXT("Entities that start replicating carry an optional Iris server frame stamp, so SceneGraph.Transform.StampReplicatedServerFrame can turn stamping on and off at any time. Costs one bit per entity batch while no stamp is set. Read when an entity starts replicating."),
	ECVF_Default);

static bool bStampReplicatedServerFrame = false;
static FAutoConsoleVariableRef CVarStampReplicatedServerFrame(
	TEXT("SceneGraph.Transform.StampReplicatedServerFrame"),
	bStampReplicatedServerFrame,
	TEXT("Every server LocalTransform write sets the entity's Iris server frame stamp from the replicated movement handler frame, and clients let the handler claim received stamped transforms. Applies to entities that started replicating with SceneGraph.Transform.AllowServerFrameStamp. The CadenceSceneGraph plugin sets it to the value of cadence.Enable at every world init and on every cadence.Enable change."),
	ECVF_Default);

// VNI classes are imported through UHT without CLASS_Native.
static bool IsNativeClass(const UClass& Class)
{
	if (Class.HasAnyClassFlags(CLASS_Native))
	{
		return true;
	}

	const UVerseClass* VerseClass = Cast<UVerseClass>(&Class);
	return VerseClass && (VerseClass->IsUHTNative() || VerseClass->IsNativeBound());
}

// In cooked, streaming cells live in their own external packages and act as the entity's container.
// In editor data (which SEW also runs against via -game), entity external packages exist, so the IsPackageExternal branch is
// cooked-only; editor walks all the way up to the level.
UObject* GetReplicationContainerForComponent(verse::replication_component* ReplicationComponent)
{
	UObject* ObjectContainer = ReplicationComponent;

	while (ObjectContainer && !ObjectContainer->IsA<ULevel>())
	{
#if !WITH_EDITOR
		if (ObjectContainer->IsPackageExternal())
		{
			ObjectContainer = ObjectContainer->GetPackage();
			break;
		}
#endif // !WITH_EDITOR

		ObjectContainer = ObjectContainer->GetOuter();
	}

	check(ObjectContainer);
	return ObjectContainer;
}

FVector FindLocationOfEntity(verse::entity* Entity, verse::replication_component* ReplicationComponent)
{
	if (ReplicationComponent->HasLocation())
	{
		verse::transform_component* Transform = Entity->GetComponentByType<verse::transform_component>();
		ensure(Transform);
		return Transform ? Transform->GetGlobalFTransform().GetLocation() : FVector::ZeroVector;
	}

	return FVector::ZeroVector;
}

void AddSubObjectToRepSystem(UEngineReplicationBridge* Bridge, verse::replication_component* RepComp, bool bForceNewHandle, FNetRefHandle EntityNetRefHandle, FNetRefHandle OwnerNetRefHandle,  UObject* SubObjectToReplicate, ELifetimeCondition NetCondition)
{
	check(Bridge);

	// TODO: Delete this when deprecating the replication_component::AddReplicatedData function
	const bool bIsComponent = SubObjectToReplicate->IsA<verse::component>();
	FNetRefHandle LastReplicatedCompHandle;
	if (bIsComponent)
	{
		if (const UObject* LastReplicatedComponent = RepComp->GetLastReplicatedComponent())
		{
			LastReplicatedCompHandle = Bridge->GetReplicatedRefHandle(LastReplicatedComponent);
		}

		RepComp->PushReplicatedComponent(CastChecked<verse::component>(SubObjectToReplicate));
	}

	const UObjectReplicationBridge::FSubObjectReplicationParams Params
	{
		.RootObjectHandle = EntityNetRefHandle,
		.ParentSubObjectHandle = OwnerNetRefHandle,
		.InsertRelativeToSubObjectHandle = LastReplicatedCompHandle, // temp
		.InsertionOrder = bIsComponent ? ESubObjectInsertionOrder::InsertAtStartOrAfterOther : ESubObjectInsertionOrder::None, // temp
		.bForceNewHandle = bForceNewHandle,
	};

	const FNetObjectFactoryId FactoryId = bIsComponent ? FNetObjectFactoryRegistry::GetFactoryIdFromName(UNetComponentFactory::GetFactoryName()) : Bridge->GetSubObjectFactoryId();

	// Start replicating the subobject
	const FNetRefHandle SubObjectNetRefHandle = ((UObjectReplicationBridge*)Bridge)->StartReplicatingSubObject(SubObjectToReplicate, Params, FactoryId);

	const bool bWasStarted = SubObjectNetRefHandle.IsValid();

	// Assign the NetCondition if there is one
	if (bWasStarted && NetCondition != ELifetimeCondition::COND_None)
	{
		Bridge->SetSubObjectNetCondition(SubObjectNetRefHandle, NetCondition);
	}
}

/**
 * Info required to add a replicated subobject to a replication system.
 * @param SubObject: The subobject to replicate
 * @param Parent: The parent of the subobject. The parent should always be replicated before the subobject.
 * @param NetCondition: The replication condition of the subobject.
 */
struct FSubObjectChain
{
	UObject* SubObject = nullptr;
	const UObject* Parent = nullptr;
	ELifetimeCondition NetCondition = COND_None;
};

/** 
 * Builds a list of all children of the given parent, including their sub-children.
 * If a subobject is set to COND_Never, it and it's children won't be added to the list.
 * The list is sorted in the intended replication order.
 */
void BuildSubObjectChain(const FReplicatedDataRegistry& SubObjectRegistry, UObject* Parent, TArray<FSubObjectChain>& OutSubObjectChain)
{
	using namespace UE::Net::Private;

	if (const FSubObjectsOfParent* List = SubObjectRegistry.ChildrenLists.FindByKey(FObjectKey(Parent)))
	{
		OutSubObjectChain.Reserve(OutSubObjectChain.Num() + List->Children.Num());

		for (const FSubObjectEntry& SubObjectEntry : List->Children)
		{
			if (SubObjectEntry.GetNetCondition() == COND_Never)
			{
				continue;
			}

			OutSubObjectChain.Emplace(FSubObjectChain
			{
				.SubObject = SubObjectEntry.SubObject,
				.Parent = Parent,
				.NetCondition = SubObjectEntry.GetNetCondition(),
			});

			BuildSubObjectChain(SubObjectRegistry, SubObjectEntry.SubObject, OutSubObjectChain);
		}
	}
}

/**
 * Same function as BuildReplicatedSubObjectChain but does not export any extra info
 */
void BuildLeanSubObjectChain(const FReplicatedDataRegistry& SubObjectRegistry, UObject* Parent, TArray<UObject*>& OutSubObjectChain)
{
	if (const FSubObjectsOfParent* List = SubObjectRegistry.ChildrenLists.FindByKey(FObjectKey(Parent)))
	{
		OutSubObjectChain.Reserve(OutSubObjectChain.Num() + List->Children.Num());

		for (const FSubObjectEntry& SubObjectEntry : List->Children)
		{
			if (SubObjectEntry.NetCondition == COND_Never)
			{
				continue;
			}

			OutSubObjectChain.Emplace(SubObjectEntry.SubObject);

			BuildLeanSubObjectChain(SubObjectRegistry, SubObjectEntry.SubObject, OutSubObjectChain);
		}
	}
}

} // end namespace Private


namespace UE::Net::EntityReplicationUtil
{

	bool IsServerWorld(verse::entity* Entity)
{
	if (!Entity)
	{
		return false;
	}
	
	// Find the world via the entity, it's outer or one of it's parent.
	UWorld* World = nullptr;
	verse::entity* EntityToTest = Entity;
	do
	{
		World = EntityToTest->GetWorld();

		if (!World)
		{
			if (UObject* Outer = EntityToTest->GetOuter())
			{
				World = Outer->GetWorld();
			}

			EntityToTest = EntityToTest->GetParentNative();
		}
	}
	while (!World && EntityToTest);

	if (!World)
	{
		ensureMsgf(World, TEXT("Entity: %s was testing client/server mode before being initialized correctly"), *GetNameSafe(Entity));
		return false;
	}

	return IsServerWorld(World);
}

bool IsServerWorld(UWorld* World)
{
	// Returns true in everything but client mode
	check(World);
	return World->IsNetMode(NM_Client) == false;
}

bool IsClientWorld(verse::entity* Entity)
{
	return !IsServerWorld(Entity);
}

bool IsClientWorld(UWorld* World)
{
	return !IsServerWorld(World);
}

bool IsInReplicatedWorld(const UWorld* World)
{
	return World && (!GIsEditor || World->WorldType == EWorldType::PIE) && (World->GetNetMode() != NM_Standalone) && (World->IsPlayingReplay() == false);
}

UWorld* GetAnyWorld(verse::entity* Entity)
{
	UWorld* World = nullptr;

	while (!World && Entity)
	{
		// If the entity has been added to a scene already, the world will be valid
		// Otherwise try to see if it is already outer to a world.
		World = Entity->GetWorld() ? Entity->GetWorld() : Entity->UObject::GetWorld();

		if (!World)
		{
			if (UObject* Outer = Entity->GetOuter())
			{
				World = Outer->GetWorld();
			}
		}

		// Search for a world on the parent 
		Entity = Entity->GetParentNative();
	}

	return World;
}

bool CanBeReplicated(verse::entity* Entity)
{
	// We have to add a replication component here so it can test it's parent state via OnInitialized.
	const verse::replication_component* RepComp = Entity->GetOrCreateComponentByType<verse::replication_component>();
	return RepComp->IsReplicationEnabled();
}

bool StartReplicatingEntity(verse::entity* Entity, verse::replication_component* ReplicationComponent)
{
	using namespace UE::Net;
	using namespace Private;

	UWorld* World = Entity->GetWorld();
	if (!World)
	{
		return false;
	}

	if (World->bIsTearingDown)
	{
		UE_LOGF(LogEntity, Warning, "EntityReplicationUtil::StartReplicatingEntity Cannot start replication of entity (%ls) as the world is being torn down.", *Entity->GetName());
		return false;
	}

	// Nothing to do if a GameNetDriver does not exist
	if (!World->GetNetDriver())
	{
		return false;
	}

	// Warn if a non-root entity is replicating while the GameNetDriver is not using Iris
	ensureMsgf(Entity->IsRootEntity() || World->GetNetDriver()->IsUsingIrisReplication(), TEXT("Entity replication does not work without Iris."));

	const FNetObjectFactoryId EntityFactoryId = FNetObjectFactoryRegistry::GetFactoryIdFromName(UNetEntityFactory::GetFactoryName());

	const bool bIsAlwaysRelevant = ReplicationComponent->IsAlwaysRelevant();
	const bool bHasLocation = ReplicationComponent->HasLocation();
	const bool bWasReparented = ReplicationComponent->WasEntityReparented();

	TArray<Private::FSubObjectChain> SubObjectChain;
	Private::BuildSubObjectChain(ReplicationComponent->GetReplicatedSubObjects(), Entity, SubObjectChain);

	bool bWasAdded = false;

	FReplicationSystemUtil::ForEachServerBridge(World, [&](UEngineReplicationBridge* Bridge)
	{
		const FNetRefHandle ExistingHandle = Bridge->GetReplicatedRefHandle(Entity);
		if (ExistingHandle.IsValid() && !Bridge->IsPendingStopReplication(ExistingHandle))
		{
			// Bail early if the entity is already replicated
			bWasAdded = true;
			return;
		}

		const FNetRefHandle EntityRefHandle = Bridge->StartReplicatingRootObject(Entity, EntityFactoryId);

		if (!EntityRefHandle.IsValid())
		{
			ensureMsgf(false, TEXT("Failed to start replication of Entity: %s"), ToCStr(Entity->GetName()));
			return;
		}

		bWasAdded = true;

		// Set a container filter group if needed
		Bridge->AddRootObjectToContainerGroup(Entity, Private::GetReplicationContainerForComponent(ReplicationComponent));

		if (verse::entity* Parent = Entity->GetParentNative())
		{
			bool bNeedsCreationDependency = true;
			if (Private::bAddCreationDependencyToStableRootParent == false)
			{
				bNeedsCreationDependency = !Parent->IsRootEntity() || Parent->IsNameStableForNetworking() == false;
			}

			if (bNeedsCreationDependency)
			{
				const FNetRefHandle ParentRefHandle = Bridge->GetReplicatedRefHandle(Parent);

				const bool bIsParentReplicated = ParentRefHandle.IsValid();
				ensureMsgf(bIsParentReplicated, TEXT("Parent: %s of entity: %s is not replicated. Cannot set a dependency link between them"), *Parent->GetName(), *Bridge->PrintObjectFromNetRefHandle(EntityRefHandle));
				if (bIsParentReplicated)
				{
					Bridge->AddCreationDependencyLink(ParentRefHandle, EntityRefHandle);

					// If we are set to schedule creation dependencies first there is no need to also add it as a dependent object
					if (const bool bAddDependentObject = (!UE::Net::IsSchedulingCreationDependenciesFirst() || Private::bForceAddDependentObjectForCreationDependency))
					{
						//TEMP: Keep the entities dependent so the parent gets replicated first (most the time) and reduce the risk of delaying the entity creation on the client
						Bridge->AddDependentObject(ParentRefHandle, EntityRefHandle);
					}
				}
			}
		}

		// New subobject list
		{
			for (const FSubObjectChain& SubObjectEntry : SubObjectChain)
			{
				ensureMsgf(SubObjectEntry.NetCondition != COND_Never, TEXT("Non-replicated subobjects should be filtered out by the Chain maker"));

				const FNetRefHandle ParentRefHandle = SubObjectEntry.Parent != Entity ? Bridge->GetReplicatedRefHandle(SubObjectEntry.Parent) : FNetRefHandle::GetInvalid();

				AddSubObjectToRepSystem(Bridge, ReplicationComponent, bWasReparented, EntityRefHandle, ParentRefHandle, SubObjectEntry.SubObject, SubObjectEntry.NetCondition);
			}
		}
	});

	// Transform writes made before the entity replicated had no stamp to update.
	if (bWasAdded)
	{
		if (verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>())
		{
			TransformComponent->StampReplicatedServerFrame();
		}
	}

	return bWasAdded;
}

void StartReplicatingSubObject(const verse::entity* Entity, verse::replication_component* RepComp, const UObject* Owner, UObject* SubObjectToReplicate, ELifetimeCondition NetCondition)
{
	using namespace Private;

	// COND_Never means don't replicate
	if (NetCondition == ELifetimeCondition::COND_Never)
	{
		return;
	}

	const FNetHandle EntityNetHandle = FNetHandleManager::GetNetHandle(Entity);
	if (!EntityNetHandle.IsValid())
	{
		// The entity needs to be replicating
		return;
	}

	const FNetHandle OwnerNetHandle = FNetHandleManager::GetNetHandle(Owner);
	if (!OwnerNetHandle.IsValid())
	{
		// The owner component also needs to be replicating
		return;
	}

	// Grab all the subobjects owned by this subobject and their children in the right replication order
	TArray<FSubObjectChain> SubObjectChain;

	// Add the parent because it is a subobject
	SubObjectChain.Emplace(FSubObjectChain
	{
		.SubObject = SubObjectToReplicate,
		.Parent = Owner,
		.NetCondition = NetCondition,
	});
	BuildSubObjectChain(RepComp->GetReplicatedSubObjects(), SubObjectToReplicate, SubObjectChain);

	// Cannot add replicated subobjects unless the entity is part of the scene
	UWorld* World = Entity->GetWorld();
	if (!World)
	{
		return;
	}

	const bool bCreateNewHandles = RepComp->WasEntityReparented();

	FReplicationSystemUtil::ForEachServerBridge(World, [&](UEngineReplicationBridge* Bridge)
	{
		const FNetRefHandle RootObjectNetRefHandle = Bridge->GetReplicatedRefHandle(EntityNetHandle);
		if (!RootObjectNetRefHandle.IsValid())
		{
			return;
		}

		for (const FSubObjectChain& SubObjectEntry : SubObjectChain)
		{
			ensure(SubObjectEntry.NetCondition != COND_Never);

			const FNetRefHandle ParentNetRefHandle = SubObjectEntry.Parent != Entity ? Bridge->GetReplicatedRefHandle(SubObjectEntry.Parent) : FNetRefHandle::GetInvalid();
			AddSubObjectToRepSystem(Bridge, RepComp, bCreateNewHandles, RootObjectNetRefHandle, ParentNetRefHandle, SubObjectEntry.SubObject, SubObjectEntry.NetCondition);
		}
		
	});
}

void StopReplicatingEntity(verse::entity* Entity, verse::replication_component* ReplicationComponent, UE::Net::EStopReplicatingReason StopReplicatingReason)
{
	UWorld* World = Entity->GetWorld();
	if (!World)
	{
		return;
	}

	const FNetObjectFactoryId EntityFactoryId = FNetObjectFactoryRegistry::GetFactoryIdFromName(UNetEntityFactory::GetFactoryName());

	// StopReplicating entity is useable on both client and servers
	FReplicationSystemUtil::ForEachSystemAndBridge(World, [Entity, ReplicationComponent, StopReplicatingReason, EntityFactoryId](UReplicationSystem* ReplicationSystem, UEngineReplicationBridge* Bridge)
	{
		FNetRefHandle RefHandle = Bridge->GetReplicatedRefHandle(Entity, EGetRefHandleFlags::EvenIfGarbage);
		if (!RefHandle.IsValid())
		{
			// Already not replicated
			return;
		}

		UE_LOGF(LogEntity, Verbose, "StopReplicatingEntity: %ls. Reason: %ls ", *Bridge->PrintObjectFromNetRefHandle(RefHandle), LexToString(StopReplicatingReason));
		ensureMsgf(IsValid(Entity), TEXT("StopReplicatingActor called on invalid entity tied to handle: %s."), *Bridge->PrintObjectFromNetRefHandle(RefHandle));

		const bool bIsServer = ReplicationSystem->IsServer();
		const bool bIsObjectDestroyed = StopReplicatingReason == EStopReplicatingReason::Destroyed;

		// TODO: It gets super odd with destruction info when used with stably named entities that are expected to start replicate again?
		// Should it be handled by RepComponent or factory? We need to know when to persistently destroy or not.

		// For static (loaded) entities, store their destruction info so clients will be told to delete them if they are loaded in the future.
		if (bIsServer && bIsObjectDestroyed && RefHandle.IsStatic())
		{
			const UE::Net::FDestructionParameters DestructionParams
			{
				.Location = Private::FindLocationOfEntity(Entity, ReplicationComponent),
				.Container = Private::GetReplicationContainerForComponent(ReplicationComponent),
				.bUseDistanceBasedPrioritization = !ReplicationComponent->IsAlwaysRelevant(),
				.NetFactoryId = EntityFactoryId,
			};

			Bridge->StoreDestructionInfo(RefHandle, DestructionParams);
		}

		// Tell the immediate children of this entity to remove their creation dependencies
		FForEachEntityHelper::VisitDescendants(Entity, [Bridge, RefHandle](TNotNull<verse::entity*> ChildEntity)
		{
			const FNetRefHandle ChildHandle = Bridge->GetReplicatedRefHandle(ChildEntity);

			if (ChildHandle.IsValid())
			{
				Bridge->RemoveCreationDependencyLink(RefHandle, ChildHandle);
			}

			return FForEachEntityHelper::EControlFlow::StepOver;
		});
		
		EEndReplicationFlags Flags = Bridge->ConvertToEndReplicationFlags(StopReplicatingReason);
		
		if (Private::bAllowAsyncStopReplication)
		{			
			// Allow replication to be restarted using the same NetObject/NetRefHandle if a call to StartReplication is made before all clients have confirmed end replication.
			// TODO: Should we do this only for static objects or for all? Currently we do it for all objects
			Flags = Flags | EEndReplicationFlags::AllowAsyncStopReplication;
			//Flags = Flags | (RefHandle.IsStatic() ? EEndReplicationFlags::AllowAsyncStopReplication : EEndReplicationFlags::None);
		}

		Bridge->StopReplicatingNetRefHandle(RefHandle, Flags);
	});
}

void StopReplicatingEntity(const verse::entity* Entity, const verse::replication_component* RepComp, UObject* SubObject)
{
	UWorld* World = Entity->GetWorld();
	if (!World)
	{
		return;
	}

	// TODO: Right now StopReplicating subobjects is server only.
	// But if clients are allowed to stop entity replication, should we allow them to stop subobject replication too ?
	bool bWasStopped = false;

	FReplicationSystemUtil::ForEachServerBridge(World, [&](UEngineReplicationBridge* Bridge)
	{
		FNetRefHandle RefHandle = Bridge->GetReplicatedRefHandle(SubObject, EGetRefHandleFlags::EvenIfGarbage);
		if (!RefHandle.IsValid())
		{
			// Already not replicated
			return;
		}

		// Stop replicating the subobject
		EEndReplicationFlags EndReplicationFlags = EEndReplicationFlags::Destroy | EEndReplicationFlags::DestroyNetHandle | EEndReplicationFlags::ClearNetPushId;

		if (Private::bAllowAsyncStopReplication)
		{			
			// TODO: Should we do this only for static objects or for all? Currently we do it for all objects
			EndReplicationFlags = EndReplicationFlags | EEndReplicationFlags::AllowAsyncStopReplication;
			//EndReplicationFlags = EndReplicationFlags | (RefHandle.IsStatic() ? EEndReplicationFlags::AllowAsyncStopReplication : EEndReplicationFlags::None);
		}

		Bridge->StopReplicatingNetRefHandle(RefHandle, EndReplicationFlags);

		bWasStopped = true;
	});
}

void StopReplicatingSubObject(const verse::entity* Entity, verse::replication_component* RepComp, UObject* SubObject)
{
	using namespace Private;

	UWorld* World = Entity->GetWorld();
	if (!World)
	{
		return;
	}

	// TODO: Right now StopReplicating subobjects is server only.
	// But if clients are allowed to stop entity replication, should we allow them to stop subobject replication too ?
	if (IsClientWorld(World))
	{
		return;
	}

	const FNetHandle EntityHandle = FNetHandleManager::GetNetHandle(Entity);
	if (!EntityHandle.IsValid())
	{
		// The root entity is not replicating
		return;
	}

	EEndReplicationFlags EndReplicationFlags = EEndReplicationFlags::Destroy | EEndReplicationFlags::DestroyNetHandle | EEndReplicationFlags::ClearNetPushId;

	if (Private::bAllowAsyncStopReplication)
	{			
		// TODO: Should we do this only for static objects or for all? Currently we do it for all objects
		EndReplicationFlags = EndReplicationFlags | EEndReplicationFlags::AllowAsyncStopReplication;
	}

	// TODO: Once we know all subobjects are registered with their proper outer, we should tell Iris to only stop replicating the top-level subobject. It will automatically remove all the child subobjects automatically.
	TArray<UObject*> SubObjectChain;
	SubObjectChain.Emplace(SubObject);
	BuildLeanSubObjectChain(RepComp->GetReplicatedSubObjects(), SubObject, SubObjectChain);

	
	FReplicationSystemUtil::ForEachServerBridge(World, [&](UEngineReplicationBridge* Bridge)
	{
		for (UObject* SubObjectToStop : SubObjectChain)
		{
			const FNetRefHandle SubObjectNetRefHandle = Bridge->GetReplicatedRefHandle(SubObjectToStop, EGetRefHandleFlags::EvenIfGarbage);
			
			if (SubObjectNetRefHandle.IsValid())
			{
				// Stop replicating the subobject
				Bridge->StopReplicatingNetRefHandle(SubObjectNetRefHandle, EndReplicationFlags);
			}
		}
	});
}

void StopReplicatingSubObjects(const verse::entity* Entity, verse::replication_component* RepComp, TArray<UObject*> SubObjects)
{
	using namespace Private;

	UWorld* World = Entity->GetWorld();
	if (!World)
	{
		return;
	}

	// TODO: Allow StopReplicating on clients too ?
	if (IsClientWorld(World))
	{
		return;
	}

	const FNetHandle EntityHandle = FNetHandleManager::GetNetHandle(Entity);
	if (!EntityHandle.IsValid())
	{
		// The root entity is not replicating
		return;
	}

	EEndReplicationFlags EndReplicationFlags = EEndReplicationFlags::Destroy | EEndReplicationFlags::DestroyNetHandle | EEndReplicationFlags::ClearNetPushId;

	if (Private::bAllowAsyncStopReplication)
	{			
		// TODO: Should we do this only for static objects or for all? Currently we do it for all objects
		EndReplicationFlags = EndReplicationFlags | EEndReplicationFlags::AllowAsyncStopReplication;
	}

	FReplicationSystemUtil::ForEachServerBridge(World, [&](UEngineReplicationBridge* Bridge)
	{
		for (UObject* SubObjectToStop : SubObjects)
		{
			const FNetRefHandle SubObjectNetRefHandle = Bridge->GetReplicatedRefHandle(SubObjectToStop, EGetRefHandleFlags::EvenIfGarbage);
			
			if (SubObjectNetRefHandle.IsValid())
			{
				// Stop replicating the subobject
				Bridge->StopReplicatingNetRefHandle(SubObjectNetRefHandle, EndReplicationFlags);
			}
		}
	});
}

void SetSubObjectNetCondition(const verse::entity* Entity, const UObject* SubObject, ELifetimeCondition NetCondition)
{
	using namespace UE::Net;

	check(Entity);
	check(SubObject);

	UWorld* World = Entity->GetWorld();
	if (!World)
	{
		return;
	}

	FReplicationSystemUtil::ForEachServerBridge(World, [&](UEngineReplicationBridge* Bridge)
	{
		const FNetRefHandle SubObjectHandle = Bridge->GetReplicatedRefHandle(SubObject);
		if (!SubObjectHandle.IsValid())
		{
			UE_LOGF(LogEntity, Error, "SetSubObjectNetCondition for %ls::%ls failed because the subobject is not replicated", *GetNameSafe(Entity), *GetNameSafe(SubObject));
			ensure(false);
			return;
		}
		
		Bridge->SetSubObjectNetCondition(SubObjectHandle, NetCondition);
	});
}

void SetObjectNeedsWorldLocationUpdate(const verse::entity* Entity, bool bNeedsUpdating)
{
	using namespace UE::Net;

	FReplicationSystemUtil::ForEachServerBridge(Entity->GetWorld(), [Entity, bNeedsUpdating](UEngineReplicationBridge* Bridge)
	{
		const FNetRefHandle RefHandle = Bridge->GetReplicatedRefHandle(Entity);
		if (RefHandle.IsValid())
		{
			Bridge->SetObjectNeedsWorldLocationUpdate(RefHandle, bNeedsUpdating);
		}
	});
}

bool IsReplicatedServerFrameStampAllowed()
{
	return Private::bAllowServerFrameStamp;
}

bool IsReplicatedServerFrameStampEnabled()
{
	return Private::bStampReplicatedServerFrame;
}

bool SetReplicatedServerFrameStamp(const verse::entity* Entity, int32 ServerFrame)
{
	using namespace UE::Net;

	bool bHasStamp = false;
	FReplicationSystemUtil::ForEachServerSystemAndBridge(Entity->GetWorld(), [Entity, ServerFrame, &bHasStamp](UReplicationSystem* ReplicationSystem, UEngineReplicationBridge* Bridge)
	{
		const FNetRefHandle RefHandle = Bridge->GetReplicatedRefHandle(Entity);
		if (!RefHandle.IsValid())
		{
			return;
		}

		// Entities that started replicating while the stamp was not allowed don't carry one.
		if (!ReplicationSystem->IsReplicatingServerFrameStamp(RefHandle))
		{
			return;
		}

		if (ReplicationSystem->GetServerFrameStamp(RefHandle) != ServerFrame)
		{
			ReplicationSystem->SetServerFrameStamp(RefHandle, ServerFrame);
		}
		bHasStamp |= ServerFrame != INDEX_NONE;
	});
	return bHasStamp;
}

FName GetSceneGraphParentRelevancyFilterName()
{
	return Private::SceneGraphParentRelevancyFilterName.Resolve();
}

void MakeLifetimePropertiesPushBased(const UObject& Object, const UClass& NativeClass, TArray<FLifetimeProperty>& OutLifetimeProps)
{
#if WITH_PUSH_MODEL
	if (!Private::bMakeVerseComponentPropertiesPushModel)
	{
		return;
	}

	for (const UClass* Class = Object.GetClass(); Class && Class->IsChildOf(&NativeClass); Class = Class->GetSuperClass())
	{
		// Native subclasses write their members from C++ and must opt in from their own GetLifetimeReplicatedProps.
		if (Class != &NativeClass && Private::IsNativeClass(*Class))
		{
			continue;
		}

		for (TFieldIterator<FProperty> It(Class, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			const FProperty* Property = *It;
			if (!Property->HasAnyPropertyFlags(CPF_Net))
			{
				continue;
			}

			for (int32 ArrayIndex = 0; ArrayIndex < Property->ArrayDim; ++ArrayIndex)
			{
				const int32 RepIndex = Property->RepIndex + ArrayIndex;

				// If the lifetime property already is registered, we just mark it as pushbased.
				if (FLifetimeProperty* Existing = OutLifetimeProps.FindByPredicate([RepIndex](const FLifetimeProperty& LifetimeProperty) { return LifetimeProperty.RepIndex == RepIndex; }))
				{
					Existing->bIsPushBased = true;
				}
				else
				{
					OutLifetimeProps.Emplace(RepIndex, COND_None, REPNOTIFY_OnChanged, /*bInIsPushBased*/ true);
				}
			}
		}
	}
#endif // WITH_PUSH_MODEL
}

void MarkPropertyDirty(const UObject& Owner, const void* Member)
{
#if WITH_PUSH_MODEL
	const UObject* OwnerObject = &Owner;
	if (OwnerObject->GetNetPushIdDynamic() == uint64(int64(INDEX_NONE)))
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(EntityReplicationUtil_MarkPropertyDirty)

	for (const FRepRecord& RepRecord : OwnerObject->GetClass()->ClassReps)
	{
		if (RepRecord.Property->ContainerPtrToValuePtr<void>(OwnerObject, RepRecord.Index) == Member)
		{
			MARK_PROPERTY_DIRTY_STATIC_ARRAY_INDEX(OwnerObject, RepRecord.Property, RepRecord.Index);
			return;
		}
	}

	ensureMsgf(false, TEXT("MarkPropertyDirty was passed a member of %s that is not a replicated property."), *OwnerObject->GetClass()->GetName());
#endif // WITH_PUSH_MODEL
}

} // end namespace UE::Net::EntityReplicationUtil
