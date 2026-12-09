// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetEntityFactory.h"

#include "Component.h"
#include "Entity.h"
#include "EntityReplicator.h"
#include "EntityReplicationUtil.h"
#include "EntityVerseEngineSubsystem.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"

#include "Engine/NetDriver.h"
#include "Engine/World.h"

#include "Iris/Core/IrisLog.h"

#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializationContext.h"
#include "Iris/Serialization/ObjectNetSerializer.h"
#include "Iris/ReplicationSystem/NameTokenStore.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"

#include "Misc/PackageName.h"

#include "Net/UnrealNetwork.h"

#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"

#include "Utils/ContentScopeRepository.h"

//------------------------------------------------------------------------

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetEntityFactory)
namespace UE::Net::Private
{
	//TODO: Should eventually be deleted for a more global user-facing solution
	static float EntityReplicatorNetCullDistanceOverride = -1.f;
	static FAutoConsoleVariableRef CVarEntityReplicatorNetCullDistanceOverride(
		TEXT("Entity.Net.EntityReplicatorNetCullDistanceOverride"),
		EntityReplicatorNetCullDistanceOverride,
		TEXT("If greater than zero, will override the net cull distance for all entity replicators."),
		ECVF_Default);

	// This should be used for local debugging only. Replicating object names across a session is very costly and should not be a useful feature.
	static bool bReplicateEntityName = false;
	static FAutoConsoleVariableRef CVarReplicateEntityName(
		TEXT("Entity.Net.ReplicateEntityName"),
		bReplicateEntityName,
		TEXT("When true, entities with non-default names replicate their name to clients. Server-side only"),
		ECVF_Default);

	static bool bUseParentRelevancyGridFilter = true;
	static FAutoConsoleVariableRef CVarUseParentRelevancyGridFilter(
		TEXT("Entity.Net.UseParentRelevancyGridFilter"),
		bUseParentRelevancyGridFilter,
		TEXT("When true, spatial entities are routed to the ParentRelevancyGrid filter so any ancestor entity stays net-relevant on a connection while one of its descendants is in scope. When false, falls back to the bridge's default spatial filter. Only affects entities registered after this changes."),
		ECVF_Default);

	//TODO: Temp until validated live
	static bool bRemoveReplicatedChildEntityOnAttach = true;
	static FAutoConsoleVariableRef CVarRemoveReplicatedChildEntityOnAttach(
		TEXT("Entity.Net.RemoveReplicatedChildEntityOnAttach"),
		bRemoveReplicatedChildEntityOnAttach,
		TEXT("When a client starts replicating an entity, we remove any replicated children that came with the entity (ex: prefabs). Those children will only be added later when they themselves start replicating"),
		ECVF_Default);

	//TODO: Temp until validated live
	static bool bAddComponentsInBatch = true;
	static FAutoConsoleVariableRef CVarAddComponentsInBatch(
		TEXT("Entity.Net.AddComponentsInBatch"),
		bAddComponentsInBatch,
		TEXT("When components are initialized on the client, add them to the entity in a single batch request. This allows co-dependencies to access the replicated instances instead of wrongly creating a new local instance."),
		ECVF_Default);

	// Temporary rollback switch until the reattach skip is validated live; remove once proven.
	static bool bSkipEntityReattachWhenParentCorrect = true;
	static FAutoConsoleVariableRef CVarSkipEntityReattachWhenParentCorrect(
		TEXT("Entity.Net.SkipEntityReattachWhenParentCorrect"),
		bSkipEntityReattachWhenParentCorrect,
		TEXT("When true, a stable entity whose current parent already matches its creation header keeps its attachment "
			"instead of being removed and re-added, avoiding a full lifecycle teardown and re-initialization."),
		ECVF_Default);

	static bool bMarkForGarbageEntity = true;
	static FAutoConsoleVariableRef CVarMarkForGarbageEntity(
		TEXT("Entity.Net.MarkForGarbageEntity"),
		bMarkForGarbageEntity,
		TEXT("When false we stop marking for garbage dynamic replicated entities that are no longer relevant to the client."),
		ECVF_Default);

	static FName EntityFactoryName(TEXT("NetEntityFactory"));

	static bool bEnableUpdateWorldLocationsOnDemand = true;
	static FAutoConsoleVariableRef CVarOnlyUpdateWorldLocationsOnDemand(
		TEXT("Entity.Net.EnableUpdateWorldLocationsOnDemand"),
		bEnableUpdateWorldLocationsOnDemand,
		TEXT("When true allow a world location to be updated on demand (e.g. when an object's transform changes). When false update the world location every frame."),
		ECVF_ReadOnly);

} // end namespace UE::Net::Private

namespace UE::Net
{

void FNetSubobjectAccessOverride::FillFrom(TNotNull<const UBaseVerseSubobject*> Subobject)
{
	const EVerseAccessLevel AccessLevel = UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Subobject).GetAccess().Get(EVerseAccessLevel::Public);
	bHasOverride = AccessLevel == EVerseAccessLevel::Public || AccessLevel == EVerseAccessLevel::EpicInternal;
	bIsEpicInternal = AccessLevel == EVerseAccessLevel::EpicInternal;

	// TODO: Resolve SOL-10638 to replicate the other levels, which also need their module or class path on the wire.
	if (!bHasOverride)
	{
		UE_LOGF(LogNetEntity, Log, "%s %ls has owning-field access %ls, which the creation header cannot carry; the client keeps its own access.", __FUNCTION__, *Subobject->GetName(), *LexToString(AccessLevel));
	}
}

void FNetSubobjectAccessOverride::Serialize(FNetBitStreamWriter* Writer) const
{
	if (Writer->WriteBool(bHasOverride))
	{
		Writer->WriteBool(bIsEpicInternal);
	}
}

void FNetSubobjectAccessOverride::Deserialize(FNetBitStreamReader* Reader)
{
	bHasOverride = Reader->ReadBool();
	bIsEpicInternal = bHasOverride && Reader->ReadBool();
}

void FNetSubobjectAccessOverride::ApplyTo(TNotNull<UBaseVerseSubobject*> Subobject) const
{
	// Applied whenever present so a re-add that goes back to Public also reaches a client that still holds the subobject.
	// TODO: Resolve SOL-10638 to replicate the declaring class too. A child the server added with its own access drops the class there, but keeps the one it has here.
	if (bHasOverride)
	{
		UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(bIsEpicInternal ? EVerseAccessLevel::EpicInternal : EVerseAccessLevel::Public));
	}
}

FString FNetSubobjectAccessOverride::ToString() const
{
	return bHasOverride ? (bIsEpicInternal ? TEXT("EpicInternal") : TEXT("Public")) : TEXT("None");
}

FString FNetEntityCreationHeader::ToString() const
{
	return FString::Printf(TEXT("\n\tFNetEntityCreationHeader (ProtocolId:0x%x):\n\t"
								"%s\n\t"
								"StableEntityReference=%s\n\t"
								"ParentEntity=%s\n\t"
								"bUseDefaultEntityClass=%s\n\t"
								"EntityClassReference=%s\n\t"
								"AccessOverride=%s")
							, GetProtocolId()
							, bIsStableEntity?TEXT("Stable"):TEXT("Dynamic")
							, *StableEntityReference.ToString()
							, *ParentEntity.ToString()
							, bUseDefaultEntityClass?TEXT("DefaultClass"):TEXT("Custom")
							, *EntityClassReference.ToString()
							, *AccessOverride.ToString()
						   );
}

} // end namespace UE::Net

//------------------------------------------------------------------------

FName UNetEntityFactory::GetFactoryName()
{ 
	return UE::Net::Private::EntityFactoryName;
}

verse::entity* UNetEntityFactory::FindParentEntity(const FInstantiateContext& Context, const UE::Net::FNetObjectReference& ParentReference, FInstantiateResult& OutErrorResult) const
{
	ensure(ParentReference.IsValid());
		
	UObject* Parent = Bridge->ResolveObjectReference(ParentReference, Context.ResolveContext);
	if (!Parent)
	{
		if (UE_LOG_ACTIVE(LogNetEntity, Error))
		{
			const FString ParentReferenceStr = Bridge->DescribeObjectReference(ParentReference, Context.ResolveContext);
			UE_LOGF(LogNetEntity, Error, "%s Failed to resolve parent reference: %ls. Entity with Handle: %ls could not be instantiated.",
				__FUNCTION__, *ParentReferenceStr,
				*Context.Handle.ToString());
			OutErrorResult.FailureDiagnosticMessage = FString::Printf(TEXT("Parent entity not found. ParentReference: %s"), *ParentReferenceStr);
		}

		return nullptr;
	}

	verse::entity* EntityParent = Cast<verse::entity>(Parent);
	if (!EntityParent)
	{
		if (UE_LOG_ACTIVE(LogNetEntity, Error))
		{
			const FString ParentNameStr = GetNameSafe(Parent);
			const FString ParentReferenceStr = Bridge->DescribeObjectReference(ParentReference, Context.ResolveContext);
			UE_LOGF(LogNetEntity, Error, "%s Parent entity: %ls (reference: %ls) is not a verse::entity. Cannot instantiate entity: %ls",
				__FUNCTION__, *ParentNameStr, *ParentReferenceStr, *Context.Handle.ToString());
			OutErrorResult.FailureDiagnosticMessage = FString::Printf(TEXT("Parent is not an entity. Parent: %s, ParentReference: %s"), *ParentNameStr, *ParentReferenceStr);
		}
		
		return nullptr;
	}

	return EntityParent;
}

UNetEntityFactory::FInstantiateResult UNetEntityFactory::InstantiateReplicatedObjectFromHeader(const FInstantiateContext& Context, const UE::Net::FNetObjectCreationHeader* Header)
{
	using namespace UE::Net;

	UEngineReplicationBridge* EngineBridge = CastChecked<UEngineReplicationBridge>(Bridge);

	const FNetEntityCreationHeader* EntityHeader = static_cast<const FNetEntityCreationHeader*>(Header);

	// Fill the extra creation data in the replication component of the entity
	auto OnEntityInstantiated = [&](verse::entity* EntityPtr)
	{
		verse::replication_component* RepComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(EntityPtr);
		RepComponent->StableComponentClassesRemoved.Reset(EntityHeader->ComponentClassesRemoved.Num());

		// Remove stable components that also have been removed on the server.
		for (const FNetObjectReference& ClassRef : EntityHeader->ComponentClassesRemoved)
		{
			UClass* ClassToRemove = Cast<UClass>(Bridge->ResolveObjectReference(ClassRef, Context.ResolveContext));
			if (IsValid(ClassToRemove))
			{
				RepComponent->StableComponentClassesRemoved.Emplace(MoveTemp(ClassToRemove));
			}
			else
			{
				UE_LOGF(LogNetEntity, Error, "%s Could not resolve Component class %ls for entity %ls with Handle: %ls. Component will not be removed from the entity", __FUNCTION__, *Bridge->DescribeObjectReference(ClassRef, Context.ResolveContext), *GetNameSafe(EntityPtr), *Context.Handle.ToString());
				ensureMsgf(false, TEXT("Could not find UClass from net reference"));
			}
		}

		// Detach all children that were allocated along with this entity.
		// They will be re-added only when they themselves become relevant
		if (Private::bRemoveReplicatedChildEntityOnAttach)
		{
			const bool bIsFullyStableEntity = EntityPtr->IsFullNameStableForNetworking();

			//TODO: This behavior will be extended to fully stable (loaded) and root entities later
			if (!bIsFullyStableEntity && !EntityPtr->IsRootEntity())
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(UNetEntityFactory::RemoveReplicatedChildEntityOnAttach);

				TArray<TNotNull<verse::entity*>> ReplicatedChildEntities;

				// Build the list of replicated child entities
				{
					TArray<TNonNullPtr<verse::entity>> ChildEntities;
					EntityPtr->GetEntities(ChildEntities);
					ReplicatedChildEntities.Reserve(ChildEntities.Num());
	
					// Look if any children entities have a replication_component and disabled replication with it.
					for (verse::entity* ChildEntity : ChildEntities)
					{
						verse::replication_component* ChildRepComp = ChildEntity->GetComponentByType<verse::replication_component>();
					
						// If they don't have a component we can assume the entity is replicated.
						if (ChildRepComp == nullptr || ChildRepComp->IsReplicationEnabled() == true)
						{
							ReplicatedChildEntities.Emplace(ChildEntity);
						}
					}
				}

				// Store the removed entities so they don't get GC
				for (verse::entity* ChildEntity : ReplicatedChildEntities)
				{
					if (ChildEntity->IsNameStableForNetworking())
					{
						verse::replication_component* ChildRepComp = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ChildEntity);
						ChildRepComp->StoreEntityInParent();
					}
					else
					{
						UE_LOGF(LogNetEntity, Error, "%s New replicated entity: %ls (0x%p) has a dynamic child entity: %ls 0x%p attached to it. That is not expected", __FUNCTION__, *GetNameSafe(EntityPtr), EntityPtr, *GetNameSafe(ChildEntity), ChildEntity);
					}
				}

				// Now remove the child entities
				const bool bSuccess = EntityPtr->RemoveEntitiesNative(MakeArrayView(ReplicatedChildEntities));
				ensure(bSuccess);
			}
		}
	};

	// For stable entities, just find and bind them.
	if (EntityHeader->bIsStableEntity)
	{
		verse::entity* EntityPtr = Cast<verse::entity>(Bridge->ResolveObjectReference(EntityHeader->StableEntityReference, Context.ResolveContext));

		if (!EntityPtr)
		{
			FInstantiateResult InstantiateResult;
			if (UE_LOG_ACTIVE(LogNetEntity, Error))
			{
				const FString EntityReferenceStr = Bridge->DescribeObjectReference(EntityHeader->StableEntityReference, Context.ResolveContext);
				UE_LOGF(LogNetEntity, Error, "%s Failed to resolve stable entity reference: %ls for Handle: %ls. Could not find stable entity to bind to.", __FUNCTION__, *EntityReferenceStr, *Context.Handle.ToString());
				InstantiateResult.FailureDiagnosticMessage = FString::Printf(TEXT("Stable entity not found. EntityReference: %s"), *EntityReferenceStr);
			}
			return InstantiateResult;
		}

		if (!IsValid(EntityPtr))
		{
			FInstantiateResult InstantiateResult;
			if (UE_LOG_ACTIVE(LogNetEntity, Error))
			{
				const FString EntityReferenceStr = Bridge->DescribeObjectReference(EntityHeader->StableEntityReference, Context.ResolveContext);
				UE_LOGF(LogNetEntity, Error, "%s ResolveObjectReference returned an invalid pointer: (0x%p) from reference: %ls for Handle: %ls", __FUNCTION__, EntityPtr, *EntityReferenceStr, *Context.Handle.ToString());
				InstantiateResult.FailureDiagnosticMessage = FString::Printf(TEXT("Stable entity resolved to invalid pointer. EntityReference: %s"), *EntityReferenceStr);
			}
			
			ensureMsgf(false, TEXT("Invalid pointer found by ResolveObjectReference"));

			return InstantiateResult;
		}

		// Apply before any reparenting so no lifetime notification observes the stable entity with its previous access.
		EntityHeader->AccessOverride.ApplyTo(EntityPtr);

		// If this entity has a parent different from it's outer
		if (EntityHeader->bHasDifferentParentFromOuter)
		{ 
			FInstantiateResult ErrorResult;
			verse::entity* ParentEntityPtr = FindParentEntity(Context, EntityHeader->ParentEntity, ErrorResult);
			if (!ParentEntityPtr)
			{
				return ErrorResult;
			}

			if (Private::bSkipEntityReattachWhenParentCorrect && EntityPtr->GetParentNative() == ParentEntityPtr)
			{
				UE_LOGF(LogNetEntity, Verbose, "%s Stable entity %ls already parented to %ls, skipping reattach for Handle: %ls", __FUNCTION__, *GetNameSafe(EntityPtr), *GetNameSafe(ParentEntityPtr), *Context.Handle.ToString());
			}
			else
			{
				// Remove the entity from it's current parent. This can happen for stable entities on their first replication.
				EntityPtr->RemoveFromParentNative();
				FEntityNetworkAccess::SetParent(EntityPtr, ParentEntityPtr);
			}
		}

		UE_LOGF(LogNetEntity, Verbose, "%s Resolved stable entity %ls with Handle: %ls via %ls", __FUNCTION__, *GetNameSafe(EntityPtr), *Context.Handle.ToString(), *Bridge->DescribeObjectReference(EntityHeader->StableEntityReference, Context.ResolveContext));

		OnEntityInstantiated(EntityPtr);

		FInstantiateResult InstantiateResult = FInstantiateResult { .Instance = EntityPtr };

		if (UE::Net::Private::bAddComponentsInBatch)
		{
			InstantiateResult.Flags = EReplicationBridgeCreateNetRefHandleResultFlags::AlwaysNetInitSubObjectsBeforeRoot;
		}
		
		return InstantiateResult;
	}

	// For dynamic entities, spawn a new one and attach it to it's parent

	// Start by finding the parent
	verse::entity* EntityParent = nullptr;
	{
		FInstantiateResult ErrorResult;
		EntityParent = FindParentEntity(Context, EntityHeader->ParentEntity, ErrorResult);

		if (!EntityParent)
		{
			return ErrorResult;
		}
	}

	// Find the class to use as the template
	UObject* EntityClassObj = EntityHeader->bUseDefaultEntityClass ? verse::entity::StaticClass() : Bridge->ResolveObjectReference(EntityHeader->EntityClassReference, Context.ResolveContext);
	UClass* EntityClass = Cast<UClass>(EntityClassObj);

	if (!EntityClass)
	{
		FInstantiateResult ErrorResult;
		if (UE_LOG_ACTIVE(LogNetEntity, Error))
		{
			const FString EntityClassReferenceStr = Bridge->DescribeObjectReference(EntityHeader->EntityClassReference, Context.ResolveContext);
			UE_LOGF(LogNetEntity, Error, "%s Failed to find entity class from reference: %ls. Cannot instantiate entity with Handle: %ls",
				__FUNCTION__, *EntityClassReferenceStr, *Context.Handle.ToString());
			ErrorResult.FailureDiagnosticMessage = FString::Printf(TEXT("Entity class not found. EntityClassReference: %s"), *EntityClassReferenceStr);
		}
		return ErrorResult;
	}

	FName NewEntityName = EntityHeader->EntityName;
	// If a name was replicated, make sure it's locally unique so we don't pick up an existing pointer when calling NewObject
	if (NewEntityName != NAME_None)
	{
		if (StaticFindObjectFastInternal(nullptr, EntityParent, EntityHeader->EntityName) != nullptr)
		{
			NewEntityName = MakeUniqueObjectName(EntityParent, EntityClass, EntityHeader->EntityName);
		}
	}

	verse::entity* EntityPtr = NewObject<verse::entity>(EntityParent, EntityClass, NewEntityName);

	if (!EntityPtr)
	{
		FInstantiateResult ErrorResult;
		if (UE_LOG_ACTIVE(LogNetEntity, Error))
		{
			const FString EntityClassStr = GetNameSafe(EntityClass);
			UE_LOGF(LogNetEntity, Error, "%s Could not spawn entity from class %ls. Cannot instantiate entity with Handle: %ls", __FUNCTION__, *EntityClassStr, *Context.Handle.ToString());
			ErrorResult.FailureDiagnosticMessage = FString::Printf(TEXT("Failed to spawn entity. EntityClass: %s"), *EntityClassStr);
		}
		return ErrorResult;
	}

	EntityHeader->AccessOverride.ApplyTo(EntityPtr);

	// We don't add the entity to it's parent until PostNetInit and any preloading is done.

	FInstantiateResult Result;
	Result.Instance = EntityPtr;
	Result.Flags |= EReplicationBridgeCreateNetRefHandleResultFlags::AllowDestroyInstanceFromRemote;

	if (UE::Net::Private::bAddComponentsInBatch)
	{
		Result.Flags |= EReplicationBridgeCreateNetRefHandleResultFlags::AlwaysNetInitSubObjectsBeforeRoot;
	}

	UE_LOGF(LogNetEntity, Verbose, "%s Spawned dynamic entity %ls with Handle: %ls (parented to %ls, found via %ls)", 
		__FUNCTION__,
		*GetNameSafe(EntityPtr), 
		*Context.Handle.ToString(), 
		*GetNameSafe(EntityParent), *Bridge->DescribeObjectReference(EntityHeader->ParentEntity, Context.ResolveContext));

	OnEntityInstantiated(EntityPtr);

	return Result;
}

void UNetEntityFactory::PostInstantiation(const FPostInstantiationContext& Context)
{
	UE_LOGF(LogNetEntity, VeryVerbose, "UNetEntityFactory::PostInstantiation for %ls (0x%p)", *GetNameSafe(Context.Instance), Context.Instance);
}

void UNetEntityFactory::PostInit(const FPostInitContext& Context)
{
	UE_LOGF(LogNetEntity, VeryVerbose, "UNetEntityFactory::PostInit for %ls (0x%p) | %ls", *GetNameSafe(Context.Instance), Context.Instance, *Bridge->PrintObjectFromNetRefHandle(Context.Handle));

	verse::entity* Entity = Cast<verse::entity>(Context.Instance);
	if (!Entity)
	{
		return;
	}

	verse::replication_component* RepComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
	checkf(RepComponent, TEXT("Expecting the replication component to either exist or be created"));

	// Tell ReplicationComponent the entity received all it's replicated properties and is net-initialized.
	// The component will then trigger Async Loding requests or add the entity immediately to it's parent
	RepComponent->OnEntityPostNetInit();
}

TOptional<UNetObjectFactory::FWorldInfoData> UNetEntityFactory::GetWorldInfo(const FWorldInfoContext& Context) const
{
	using namespace UE::Net;

	verse::entity* Entity = Cast<verse::entity>(Context.Instance);

	if (!Entity)
	{
		ensureMsgf(Entity, TEXT("UNetEntityFactory::GetWorldInfo received invalid replicated instance: %s | NetRefHandle: %s"), *GetNameSafe(Context.Instance), *Context.Handle.ToString());
		return NullOpt;
	}

	verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>();
	if (!TransformComponent)
	{
		ensureMsgf(TransformComponent, TEXT("WorldLocation requested for entity %s but it does not have a transform_component"), *Bridge->PrintObjectFromNetRefHandle(Context.Handle));
		return NullOpt;
	}

	verse::replication_component* ReplicationComponent = Entity->GetComponentByType<verse::replication_component>();
	ensureMsgf(ReplicationComponent, TEXT("Entity: %s is replicating without a replication_component!"), *GetNameSafe(Entity));
	if (!ReplicationComponent)
	{
		return NullOpt;
	}

	FWorldInfoData OutData;

	if (EnumHasAnyFlags(Context.InfoRequested, EWorldInfoRequested::Location))
	{
		const FTransform Transform = TransformComponent->GetGlobalFTransform();
		OutData.WorldLocation = Transform.GetLocation();
	}
	
	if (EnumHasAnyFlags(Context.InfoRequested, EWorldInfoRequested::CullDistance))
	{
		if (Private::EntityReplicatorNetCullDistanceOverride > 0.0f)
		{
			OutData.CullDistance = Private::EntityReplicatorNetCullDistanceOverride;
		}
		else
		{
			OutData.CullDistance = (float)ReplicationComponent->GetNetCullDistance();
		}
	}

	return OutData;
}

void UNetEntityFactory::PostInitSubObjects(const FPostInitSubObjectsContext& Context)
{
	// New path that adds components together.
	if (!UE::Net::Private::bAddComponentsInBatch)
	{
		return;
	}

	UE_LOGF(LogNetEntity, Verbose, "%s for %ls (0x%p) | %ls | %d new subobjects", __FUNCTION__, *GetNameSafe(Context.RootObjectInstance), Context.RootObjectInstance,
		*Bridge->PrintObjectFromNetRefHandle(Context.RootObjectHandle), Context.NetInitSubObjects.Num());

	verse::entity* Entity = Cast<verse::entity>(Context.RootObjectInstance);
	if (!Entity)
	{
		ensureMsgf(false, TEXT("No entity instance attached to %s : 0x%p"), *Bridge->PrintObjectFromNetRefHandle(Context.RootObjectHandle), Context.RootObjectInstance);
		return;
	}

	verse::replication_component* RepComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
	check(RepComponent);

	TArray<const TNotNull<verse::component*>> ComponentsToAdd;
	ComponentsToAdd.Reserve(Context.NetInitSubObjects.Num());

	for (const UNetObjectFactory::FPostInitContext& NewSubObject : Context.NetInitSubObjects)
	{
		UE::Net::FNetRefHandle SubObjectHandle = NewSubObject.Handle;
		if (verse::component* Component = Cast<verse::component>(Bridge->GetReplicatedObject(SubObjectHandle)))
		{
			// If the component is not part of the entity it needs to be manually added
			if (!Component->IsInEntity())
			{
				ComponentsToAdd.Emplace(Component);

				UE_LOGF(LogNetEntity, Verbose, "%s for %ls (0x%p) | Adding component: %ls (0x%p)", __FUNCTION__, *GetNameSafe(Context.RootObjectInstance), Context.RootObjectInstance, *GetNameSafe(Component), Component);
			}
		}
	}

	if (ComponentsToAdd.Num())
	{
		RepComponent->OnComponentsNetInit(ComponentsToAdd);
	}
}

void UNetEntityFactory::SubObjectCreatedFromReplication(UE::Net::FNetRefHandle RootObject, UE::Net::FNetRefHandle SubObjectCreated)
{
	// Old path that adds components one by one. Will be deprecated
	if (UE::Net::Private::bAddComponentsInBatch)
	{
		return;
	}

	UE_LOGF(LogNetEntity, Verbose, "UNetEntityFactory::SubObjectCreatedFromReplication for %ls: created %ls", *Bridge->PrintObjectFromNetRefHandle(RootObject), *Bridge->PrintObjectFromNetRefHandle(SubObjectCreated));

	if (verse::component* Component = Cast<verse::component>(Bridge->GetReplicatedObject(SubObjectCreated)))
	{
		verse::entity* Entity = Cast<verse::entity>(Bridge->GetReplicatedObject(RootObject));
		if (ensure(Entity))
		{
			// If the component is not part of the entity, add it via the replication_component
			if (!Component->IsInEntity())
			{
				verse::replication_component* RepComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
				checkf(RepComponent, TEXT("Expecting the replication component to either exist or be created"));

				// Note this can now be called on stable entities in very rare cases.
				RepComponent->OnDynamicComponentNetInit(Component);
			}
		}
		else
		{
			UE_LOGF(LogNetEntity, Error, "Component: %ls (netref: %ls) does not have a valid entity as a root object: %ls", 
				*GetNameSafe(Component),
				*Bridge->PrintObjectFromNetRefHandle(SubObjectCreated),
				*Bridge->PrintObjectFromNetRefHandle(RootObject));
		}
	}
}

void UNetEntityFactory::DetachedFromReplication(const FDetachContext& Context, const TOptional<FSubObjectDetachContext>& SubObjectContext)
{
	using namespace UE::Net;

	UE_LOGF(LogNetEntity, Verbose, "%s: %ls | Reason: %ls", __FUNCTION__, *GetNameSafe(Context.DetachedInstance), LexToString(Context.Reason));

	ensureMsgf(Context.Reason != EDetachReason::TornOff, TEXT("Tear off on entities not supported yet."));

	if (!Context.DetachedInstance)
	{
		// If the entity was already detached, nothing to do
		return;
	}

	verse::entity* DetachedEntity = Cast<verse::entity>(Context.DetachedInstance);
	if (!DetachedEntity)
	{
		UE_LOGF(LogNetEntity, Error, "UNetEntityFactory only supports verse::entity derived classes. Got %ls", ToCStr(GetNameSafe(Context.DetachedInstance->GetClass())));
		ensureMsgf(false, TEXT("UNetEntityFactory only supports verse::entity derived classes.ver Got %s"), ToCStr(GetNameSafe(Context.DetachedInstance->GetClass())));
		return;
	}

	const bool bIsStable = DetachedEntity->IsNameStableForNetworking();
	
	//TODO: Need to add a way for the server to tell when the client can fully destroy a stable entity.
	//Right now the only way a stable entity can be fully destroyed is after the server GC'd it but we don't support replicating that information down to the client.

	if (bIsStable)
	{
		// Ask the stable entity to add a reference somewhere because we don't want it to get GC'd until it's destroyed on the server.
		verse::replication_component* RepComp = DetachedEntity->GetComponentByType<verse::replication_component>();
		if (ensure(RepComp))
		{
			RepComp->StoreEntityInParent();
		}
	}

	// Queue the RemoveFromParent requests so they get done in one batch after everyone's replicated data has been processed and applied
	EntitiesScheduleForRemoval.Emplace(
		FDetachRequest
		{
			.Entity = TWeakObjectPtr<verse::entity>(DetachedEntity),
			.Reason = Context.Reason,
		});
}

void UNetEntityFactory::FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams)
{
	using namespace UE::Net;

	verse::entity* Entity = Cast<verse::entity>(Context.Object);
	if (!Entity)
	{
		UE_LOGF(LogNetEntity, Error, "UNetEntityFactory only supports verse::entity derived classes. Got %ls", ToCStr(GetNameSafe(Context.Object ? Context.Object->GetClass() : nullptr)));
		ensureMsgf(false, TEXT("UNetEntityFactory only supports verse::entity derived classes. Got %s"), ToCStr(GetNameSafe(Context.Object ? Context.Object->GetClass() : nullptr)));
		return;
	}

	const verse::replication_component* ReplicationComponent = Entity->GetComponentByType<verse::replication_component>();
	if (!ReplicationComponent || !ReplicationComponent->IsReplicationEnabled())
	{
		UE_LOGF(LogNetEntity, Error, "The verse::entity's (%ls) replication_component isn't setup to replicate.", ToCStr(Entity->GetName()));
		ensureMsgf(false, TEXT("The verse::entity's (%s) replication_component isn't setup to replicate."), ToCStr(Entity->GetName()));
		return;
	}

	const bool bIsAlwaysRelevant = ReplicationComponent->IsAlwaysRelevant();
	const bool bHasLocation = ReplicationComponent->HasLocation();
	const bool bForceNewHandle = ReplicationComponent->WasEntityReparented();

	const FName SpatialFilterName = (bHasLocation && Private::bUseParentRelevancyGridFilter)
		? UE::Net::EntityReplicationUtil::GetSceneGraphParentRelevancyFilterName()
		: Bridge->GetDefaultSpatialFilterName();
	const FName DynamicFilter = bIsAlwaysRelevant ? NAME_None : SpatialFilterName;

	OutParams.bNeedsPreUpdate = false;
	OutParams.bNeedsWorldLocationUpdate = bHasLocation;

	if (UE::Net::Private::bEnableUpdateWorldLocationsOnDemand)
	{
		OutParams.WorldLocationUpdateMethod = EWorldLocationUpdateMethod::OnDemand;
	}

	OutParams.bIsDormant = false; //TODO: Not supported yet.
	OutParams.bUseClassConfigDynamicFilter = false;
	OutParams.bUseExplicitDynamicFilter = true;
	OutParams.bForceNewHandle = bForceNewHandle;
	OutParams.bReplicateServerFrameStamp = UE::Net::EntityReplicationUtil::IsReplicatedServerFrameStampAllowed();
	OutParams.ExplicitDynamicFilterName = DynamicFilter;
	OutParams.StaticPriority = bIsAlwaysRelevant ? 1.0f : 0.0f;
	// TODO: Per instance poll frequency
	const float EntityPollFrequency = GetDefault<AEntityReplicator>()->GetNetUpdateFrequency();
	OutParams.PollFrequency = EntityPollFrequency;
}

TUniquePtr<UE::Net::FNetObjectCreationHeader> UNetEntityFactory::CreateAndFillHeader(UE::Net::FNetRefHandle Handle)
{
	using namespace UE::Net;

	// GetReplicatedObject can return null in some cases but we will ensure and handle it gracefully. If the handle resolves to the wrong type that's worthy of a check.
	verse::entity* EntityPtr = CastChecked<verse::entity>(Bridge->GetReplicatedObject(Handle), ECastCheckedType::NullAllowed);
	if (!EntityPtr)
	{
		ensureMsgf(false, TEXT("UNetEntityFactory::CreateAndFillHeader could not find entity tied to handle: %s"), *Bridge->PrintObjectFromNetRefHandle(Handle));
		return nullptr;
	}

	TUniquePtr<FNetEntityCreationHeader> EntityHeader(new FNetEntityCreationHeader);

	const FNetObjectReference EntityReference = Bridge->GetOrCreateObjectReference(EntityPtr);	

	if (EntityReference.GetRefHandle().IsStatic() || EntityPtr->IsNameStableForNetworking())
	{
		EntityHeader->bIsStableEntity = true;
		EntityHeader->StableEntityReference = EntityReference;

		UObject* EntityOuterPtr = EntityPtr->GetOuter();
		verse::entity* EntityParentPtr = EntityPtr->GetParentNative();
		if (EntityOuterPtr != EntityParentPtr && EntityParentPtr != nullptr)
		{
			EntityHeader->bHasDifferentParentFromOuter = true;
			EntityHeader->ParentEntity = Bridge->GetOrCreateObjectReference(EntityParentPtr);
		}
	}
	else
	{
		EntityHeader->bIsStableEntity = false;

		if (verse::entity* EntityParentPtr = EntityPtr->GetParentNative())
		{
			EntityHeader->ParentEntity = Bridge->GetOrCreateObjectReference(EntityParentPtr);
		}
		else
		{
			ensureMsgf(EntityPtr->IsRootEntity(), TEXT("Only root entities can exist without a Parent entity. %s will not replicate."), *GetNameSafe(EntityPtr));
		}

		UClass* EntityTemplateClass = EntityPtr->GetClass();
		if (EntityTemplateClass == verse::entity::StaticClass())
		{
			EntityHeader->bUseDefaultEntityClass = true;
		}
		else
		{
			EntityHeader->bUseDefaultEntityClass = false;
			EntityHeader->EntityClassReference = Bridge->GetOrCreateObjectReference(EntityTemplateClass);
		}

		// Replicate non-default names so the client entity has the same name as on the server.
		// Default names follow the ClassName_N pattern (plain name == class name), e.g. entity_1, entity_2.
		if (Private::bReplicateEntityName)
		{
			const FName EntityFName = EntityPtr->GetFName();
			if (EntityFName.GetComparisonIndex() != EntityPtr->GetClass()->GetFName().GetComparisonIndex())
			{
				EntityHeader->EntityName = EntityFName;
			}
		}

#if !UE_BUILD_SHIPPING
		ensureMsgf(Bridge->IsNetRefHandlePreRegistered(Handle) == false, TEXT("Pre-registration of entities isn't supported yet. %s will not be bound correctly on the client."), *Bridge->PrintObjectFromNetRefHandle(Handle));
#endif
	}

	EntityHeader->AccessOverride.FillFrom(EntityPtr);

	// Fill the components removed array
	{
		if (verse::replication_component* RepComponent = EntityPtr->GetComponentByType<verse::replication_component>())
		{
			auto ComponentClassesRemoved = RepComponent->GetComponentClassesRemoved();

			ensureMsgf(IntFitsIn<uint16>(ComponentClassesRemoved.Num()), TEXT("ComponentClassesRemoved of %s is too big. Only %d are allowed (currently %d)"), *Bridge->PrintObjectFromNetRefHandle(Handle), MAX_uint16, ComponentClassesRemoved.Num());
			const int32 MaxIndex = FMath::Min(ComponentClassesRemoved.Num(), (int32)MAX_uint16);
			for (int32 Index=0; Index < MaxIndex; ++Index)
			{
				UClass* ClassType = ComponentClassesRemoved[Index];
				if (ensure(ClassType))
				{
					EntityHeader->ComponentClassesRemoved.Emplace(Bridge->GetOrCreateObjectReference(ClassType));
				}
			}
		}
	}

	return EntityHeader;
}

TUniquePtr<UE::Net::FNetObjectCreationHeader> UNetEntityFactory::CreateAndDeserializeHeader(const UE::Net::FCreationHeaderContext& Context)
{
	using namespace UE::Net;

	TUniquePtr<FNetEntityCreationHeader> EntityHeader(new FNetEntityCreationHeader);

	FNetBitStreamReader* Reader = Context.Serialization.GetBitStreamReader();

	EntityHeader->bIsStableEntity = Reader->ReadBool();

	if (EntityHeader->bIsStableEntity)
	{
		ReadFullNetObjectReference(Context.Serialization, EntityHeader->StableEntityReference);

		EntityHeader->bHasDifferentParentFromOuter = Reader->ReadBool();

		if (EntityHeader->bHasDifferentParentFromOuter)
		{
			ReadFullNetObjectReference(Context.Serialization, EntityHeader->ParentEntity);
		}
	}
	else
	{
		ReadFullNetObjectReference(Context.Serialization, EntityHeader->ParentEntity);

		EntityHeader->bUseDefaultEntityClass = Reader->ReadBool();

		if (!EntityHeader->bUseDefaultEntityClass)
		{
			ReadFullNetObjectReference(Context.Serialization, EntityHeader->EntityClassReference);
		}

		if (Reader->ReadBool())
		{
			FNetTokenStore* TokenStore = Context.Serialization.GetNetTokenStore();
			const FNetToken NameToken = TokenStore->ReadNetTokenWithKnownType<FNameTokenStore>(Context.Serialization);
			FNameTokenStore* NameStore = TokenStore->GetDataStore<FNameTokenStore>();
			EntityHeader->EntityName = NameStore->ResolveToken(NameToken, Context.Serialization.GetRemoteNetTokenStoreState());
		}

	}

	EntityHeader->AccessOverride.Deserialize(Reader);

	// Read the removed component classes
	{
		const uint32 NumComponentClasses = Reader->ReadBits(16U);

		if (NumComponentClasses > MAX_uint16)
		{
			Context.Serialization.SetError(GNetError_BitStreamOverflow);
			return EntityHeader;
		}
		
		for (int32 Index=0; Index < (int32)NumComponentClasses; ++Index)
		{
			FNetObjectReference& ClassReference = EntityHeader->ComponentClassesRemoved.AddDefaulted_GetRef();
			ReadFullNetObjectReference(Context.Serialization, ClassReference);
		}
	}


	return EntityHeader;
}

bool UNetEntityFactory::SerializeHeader(const UE::Net::FCreationHeaderContext& Context, const UE::Net::FNetObjectCreationHeader* Header)
{
	using namespace UE::Net;

	FNetBitStreamWriter* Writer = Context.Serialization.GetBitStreamWriter();

	const FNetEntityCreationHeader* EntityHeader = static_cast<const FNetEntityCreationHeader*>(Header);

	Writer->WriteBool(EntityHeader->bIsStableEntity);

	if (EntityHeader->bIsStableEntity)
	{
		WriteFullNetObjectReference(Context.Serialization, EntityHeader->StableEntityReference);

		if (Writer->WriteBool(EntityHeader->bHasDifferentParentFromOuter))
		{
			WriteFullNetObjectReference(Context.Serialization, EntityHeader->ParentEntity);
		}
	}
	else
	{
		WriteFullNetObjectReference(Context.Serialization, EntityHeader->ParentEntity);

		Writer->WriteBool(EntityHeader->bUseDefaultEntityClass);

		if (!EntityHeader->bUseDefaultEntityClass)
		{
			WriteFullNetObjectReference(Context.Serialization, EntityHeader->EntityClassReference);
		}

		const bool bHasCustomName = !EntityHeader->EntityName.IsNone();
		Writer->WriteBool(bHasCustomName);
		if (bHasCustomName)
		{
			FNetTokenStore* TokenStore = Context.Serialization.GetNetTokenStore();
			FNameTokenStore* NameStore = TokenStore->GetDataStore<FNameTokenStore>();
			const FNetToken NameToken = NameStore->GetOrCreateToken(EntityHeader->EntityName);
			TokenStore->WriteNetTokenWithKnownType<FNameTokenStore>(Context.Serialization, NameToken);
			FNetTokenStore::AppendExport(Context.Serialization, NameToken);
		}

	}

	EntityHeader->AccessOverride.Serialize(Writer);

	// Write the removed component classes
	{
		const uint16 NumComponentsRemoved = IntCastChecked<uint16>(EntityHeader->ComponentClassesRemoved.Num());
		Writer->WriteBits(NumComponentsRemoved, 16U);
		for (int32 Index = 0; Index < NumComponentsRemoved; Index++)
		{
			WriteFullNetObjectReference(Context.Serialization, EntityHeader->ComponentClassesRemoved[Index]);
		}
	}

	return true;
}

void UNetEntityFactory::OnPostReceiveUpdate()
{
	// Destroy all entities that were requested to be destroyed from the remote connection
	for (const FDetachRequest& DetachRequest : EntitiesScheduleForRemoval)
	{
		if (verse::entity* Entity = DetachRequest.Entity.Get())
		{
			if (verse::replication_component* RepComp = Entity->GetComponentByType<verse::replication_component>())
			{
				RepComp->OnEntityDetached();
			}

			Entity->RemoveFromParentNative();

			// Dynamic entities and static destroyed entities are marked for garbage until UE-349269 is done
			if (!Entity->IsNameStableForNetworking() || DetachRequest.bFullyDestroy)
			{
				if (UE::Net::Private::bMarkForGarbageEntity)
				{
					Entity->MarkAsGarbage();
				}
			}
		}
	}

	EntitiesScheduleForRemoval.Reset();
}
