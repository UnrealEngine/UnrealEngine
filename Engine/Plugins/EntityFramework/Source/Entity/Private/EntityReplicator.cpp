// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityReplicator.h"

#include "Algo/Transform.h"
#include "Algo/RemoveIf.h"
#include "Assets/AssetTypes.h"
#include "Component.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityReplicationSupport.h"
#include "Misc/PackageName.h"
#include "Net/UnrealNetwork.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "Stats/Stats.h"
#include "TransformEntityComponent.h"
#include "TimerManager.h"
#include "Utils/ContentScopeRepository.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityReplicator)

namespace UE::Net::Private
{
	/** Temp cvar to test replicated entity destruction on client until its permanently enabled */
	bool bDestroyNotRelevantEntitiesOnClient = false;
	static FAutoConsoleVariableRef CVarDestroyNotRelevantEntitiesOnClient(
		TEXT("Entity.Net.DestroyNotRelevantEntitiesOnClient"),
		bDestroyNotRelevantEntitiesOnClient,
		TEXT("If true, entities that are no longer replicated will be deleted on the client."),
		ECVF_Default);

	// Create a stable or dynamic name for the AEntityReplicator
	FName MakeReplicatorName(UClass* Class, ULevel* Level, verse::entity* Entity)
	{
		if (Entity->IsNameStableForNetworking())
		{
			FString FullName = Entity->GetPathName();

			FullName = UWorld::RemovePIEPrefix(FullName);

			// Sanitize the pathname a bit
			if (FullName[0] == '/')
			{
				FullName.RemoveAt(0, EAllowShrinking::No);
			}
			FullName.ReplaceCharInline(':', '_', ESearchCase::CaseSensitive);
			FullName.ReplaceCharInline('/', '_', ESearchCase::CaseSensitive);

			const FName StableName(FString::Printf(TEXT("%s%s"), *FullName, EntityReplicatorConstants::StaticReplicatorNameSuffix));
			return StableName;
		}
		else
		{
			const FName ReplicatorBaseName = *FString::Printf(TEXT("%s_DynamicReplicator"), *Entity->GetName());
			return MakeUniqueObjectName(Level, Class, ReplicatorBaseName);
		}
	}

} // end namespace UE::Net::Private

DEFINE_LOG_CATEGORY(LogEntityReplicator);

FFastEntityComponentArrayItem::FFastEntityComponentArrayItem(TNotNull<verse::component*> InComponent)
	: ComponentName(InComponent->GetFName())
{
}

void FFastEntityComponentArray::AddComponent(TNotNull<verse::component*> InComponent)
{
	Components.Emplace(InComponent);
	MarkArrayDirty();
}

int32 FFastEntityComponentArray::RemoveComponent(TNotNull<verse::component*> InComponent)
{
	const int32 NumRemoved = Components.RemoveAll([&InComponent](const FFastEntityComponentArrayItem& Item)
	{
		return Item.ComponentName == InComponent->GetFName();
	});

	if (NumRemoved > 0)
	{
		MarkArrayDirty();
	}

	return NumRemoved;
}

bool FFastEntityComponentArray::ContainsComponent(TNotNull<verse::component*> InComponent) const
{
	return Components.ContainsByPredicate([&InComponent](const FFastEntityComponentArrayItem& Item)
	{
		return Item.ComponentName == InComponent->GetFName();
	});
}

TMap<FSoftObjectPath, TArray<TWeakObjectPtr<AEntityReplicator>>> AEntityReplicator::EntityToInnerReplicatorsPendingPostNetInit;

AEntityReplicator::AEntityReplicator(const FObjectInitializer& ObjectInitializer)
{
	bReplicates = true;
	bReplicateUsingRegisteredSubObjectList = true;
	bNetLoadOnClient = false;

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("SceneComponent0"));
}

void AEntityReplicator::FillReplicationParams(const FFillReplicationParamsContext& Context, FActorReplicationParams& OutParams)
{
	OutParams.FilterType = FActorReplicationParams::DefaultSpatial;
}

void AEntityReplicator::Client_Initialize(TNotNull<verse::entity*> Entity)
{
	bIsNetInitialized = true;

	EntityPtr = Entity;
	EntityOwnerPtr = Entity->GetParentNative();

	FForEachEntityComponentHelper::ForEachComponent(Entity, [this](TNotNull<verse::component*> Component)
		{
			if (Component->IsNameStableForNetworking() && Component->IsSupportedForNetworking())
			{
				NonDynamicEntityComponents.AddComponent(Component);
			}
			return true;
		});
}

#if WITH_SERVER_CODE
void AEntityReplicator::Server_Initialize(TNotNull<verse::entity*> Entity)
{
	bIsNetInitialized = true;
	
	EntityPtr = Entity;
	EntityOwnerPtr = Entity->GetParentNative();
	EntityServerPath = EntityPtr.ToSoftObjectPath();
	EntityOwnerServerPath = EntityOwnerPtr.ToSoftObjectPath();

	FForEachEntityComponentHelper::ForEachComponent(Entity, [this](TNotNull<verse::component*> Component)
	{
		if (Component->IsNameStableForNetworking() && Component->IsSupportedForNetworking())
		{
			NonDynamicEntityComponents.AddComponent(Component);
		}
		return true;
	});
}

void AEntityReplicator::Server_RemoveNonDynamicEntityComponent(TNotNull<verse::component*> EntityComponent)
{
	checkf(HasAuthority(), TEXT("Server_RemoveNonDynamicEntityComponent was called on the client!"));
	checkf(EntityComponent->IsNameStableForNetworking(), TEXT("Server_RemoveNonDynamicEntityComponent was called with a dynamic component!"));

	NonDynamicEntityComponents.RemoveComponent(EntityComponent);
}
#endif // WITH_SERVER_CODE

verse::entity* AEntityReplicator::GetEntity() const
{
	return CastChecked<verse::entity>(EntityPtr.Get(), ECastCheckedType::NullAllowed);
}

verse::entity* AEntityReplicator::GetEntityOwner() const
{
	return CastChecked<verse::entity>(EntityOwnerPtr.Get(), ECastCheckedType::NullAllowed);
}

#if WITH_EDITOR
bool AEntityReplicator::IsListedInSceneOutliner() const
{
	return false;
}

bool AEntityReplicator::IsSelectable() const
{
	return false;
}
#endif // WITH_EDITOR

void AEntityReplicator::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME_CONDITION(AEntityReplicator, EntityPtr, COND_InitialOnly);
	DOREPLIFETIME_CONDITION(AEntityReplicator, EntityOwnerPtr, COND_InitialOnly);
	
	DOREPLIFETIME_CONDITION(AEntityReplicator, EntityServerPath, COND_InitialOnly);
	DOREPLIFETIME_CONDITION(AEntityReplicator, EntityOwnerServerPath, COND_InitialOnly);

	// Note: COND_None as we need each newly created replicator to receive the most up-to-date value from the server, which isn't 
	//       guaranteed by COND_InitialOnly under Iris, as all clients (even late joining ones) receive the same cached value.
	DOREPLIFETIME_CONDITION(AEntityReplicator, NonDynamicEntityComponents, COND_None);
}

bool AEntityReplicator::IsNameStableForNetworking() const
{
	if (GetName().EndsWith(EntityReplicatorConstants::StaticReplicatorNameSuffix))
	{
		return true;
	}
	else
	{
		return Super::IsNameStableForNetworking();
	}
}

void AEntityReplicator::OnSubobjectCreatedFromReplication(UObject* NewSubobject)
{
	Super::OnSubobjectCreatedFromReplication(NewSubobject);

	if (verse::entity* Entity = Cast<verse::entity>(NewSubobject))
	{
		checkf(!bIsNetInitialized, TEXT("A new entity was replicated after AEntityReplicator had already been initialized!"));
		checkf(!EntityPendingInitialization, TEXT("A new entity was replicated, but EntityPendingInitialization is already set!"));
		EntityPendingInitialization = Entity;
	}
	else if (verse::component* EntityComponent = Cast<verse::component>(NewSubobject))
	{
		EntityComponentsPendingInitialization.Add(EntityComponent);

		if (bIsNetInitialized && !InitializePendingReplicatedComponentsHandle.IsValid())
		{
			InitializePendingReplicatedComponentsHandle = GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,[this]()
				{
					if (verse::entity* Entity = GetEntity())
					{
						InitializePendingReplicatedComponents();
					}
				}));
		}
	}
}

void AEntityReplicator::OnSubobjectDestroyFromReplication(UObject* Subobject)
{
	Super::OnSubobjectDestroyFromReplication(Subobject);

	if (verse::entity* Entity = Cast<verse::entity>(Subobject); IsValid(Entity))
	{
		// TODO: UE-223614 - Create some form of tear off/begin destroy for entities that need to persist for non-zero time on the client so they can clean up nicely, like playing destruction vfx/audio/anim, etc.

		// Remove the entity from the simulation.
		Entity->RemoveFromParent();
	}
	else if (verse::component* EntityComponent = Cast<verse::component>(Subobject); IsValid(EntityComponent))
	{
		if (EntityComponent->GetEntity())
		{
			EntityComponent->RemoveFromEntity();
		}
	}
}

void AEntityReplicator::PreDestroyFromReplication()
{
	Super::PreDestroyFromReplication();

	if (!bIsNetInitialized)
	{
		// Remove the replicator from the Pending list
		if (TArray<TWeakObjectPtr<AEntityReplicator>>* ReplicatorWaitList = EntityToInnerReplicatorsPendingPostNetInit.Find(EntityOwnerServerPath))
		{
			ReplicatorWaitList->Remove(this);
		}
	}

	// If our owner entity is still alive, then we should destroy that now since the OnSubobjectDestroyFromReplication path is only taken until the replicator itself is destroyed
	if (verse::entity* Entity = GetEntity())
	{
		UE_LOGF(LogEntityReplicator, Verbose, "AEntityReplicator::PreDestroyFromReplication RemoveFromParent '%ls(0x%p)'", *GetNameSafe(this), this);

		// Remove the object from the simulation.
		Entity->RemoveFromParent();

		// Prevent async callbacks to add this entity and its components back
		NumAssetsAsyncLoadRequests = INDEX_NONE;
		NumAssetsAsyncLoadRequestsComponents = INDEX_NONE;
	}
}

void AEntityReplicator::PostNetInit()
{
	Super::PostNetInit();

	IEntityReplicationSupport::GetReplicationSupportForLevel(GetLevel());

#if WITH_EDITOR
	FixupReplicatedSoftObjectPathsForPIE();
#endif

	checkf(!bIsNetInitialized, TEXT("AEntityReplicator has already been initialized!"));
	if (!EntityOwnerServerPath.IsNull() && !GetEntityOwner())
	{
		// Outer entity is missing; defer this request until it's available!
		EntityToInnerReplicatorsPendingPostNetInit.FindOrAdd(EntityOwnerServerPath).Add(this);
		return;
	}
	bIsNetInitialized = true;

	// Set up EntityPtr
	{
		if (EntityPendingInitialization)
		{
			EntityPtr = EntityPendingInitialization;
		}
		else if (verse::entity* EntityOwner = GetEntityOwner(); EntityOwner && !EntityPtr.IsLoaded())
		{
			// If EntityPendingInitialization is null then it means that the entity we're associated with has a stable name for networking (the same on the server and the client)
			// It could be part of the level, or it could be a DSO of another object (like a prefab) - in either case we should fix-up our client entity pointer against our resolved owner and the fixed name
			EntityPtr = FindObject<verse::entity>(EntityOwner, *FPackageName::ObjectPathToObjectName(EntityServerPath.ToString()));
		}

		if (!ensureMsgf(GetEntity(), TEXT("AEntityReplicator has no associated entity. AEntityReplicator=%s(0x%p), EntityOwnerPtr=%s(0x%p), EntityPtr=%s(0x%p), EntityOwnerServerPath=%s, EntityServerPath=%s"),
				*GetNameSafe(this), this,
				*GetNameSafe(EntityOwnerPtr.Get()), EntityOwnerPtr.Get(),
				*GetNameSafe(EntityPtr.Get()), EntityPtr.Get(),
				*EntityOwnerServerPath.ToString(),
				*EntityServerPath.ToString()))
		{
			return;
		}
	}

	// Need to initialize pending component before added any sub entity
	InitializePendingReplicatedComponents();

	// There's an order of operation issue where the replicated Transform is applied before the transform_component is initialized, which results in Transform being reset to InitialOffset
	// We work around this here be setting the transform as the entity initial transform on the client
	if (verse::transform_component* TransformComponent = GetEntity()->GetComponentByType<verse::transform_component>())
	{
		TransformComponent->SetGlobalFTransform(TransformComponent->GetGlobalFTransform());
	}

	// If EntityPtr is being initialized through OnSubObjectsReplicated we need to also add the
	// entity to its owner's entity list
	if (EntityPendingInitialization)
	{
		InitializeReplicatedEntity(GetEntity());
		EntityPendingInitialization = nullptr;
	}

	// Tell the replication component that its associated replicator exists
	//Note: Deprecated ever since entities don't use the VerseReplicator
	/*{
		verse::replication_component* ReplicationComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(GetEntity());
		checkf(ReplicationComponent, TEXT("Expecting the replication component to either exist or be created"))
		ReplicationComponent->OnReplicatorCreated(this);
	}*/

	// Note: This is safe to call here as the array only contains non-dynamic entity component references (which are serialized as their path rather than a NetGUID)
	//       If it contained dynamic entity component references then those wouldn't be valid until the unmapped objects had been fixed-up by replication on the next Tick
	DestroyMissingNonDynamicComponents();

	// Also run PostNetInit on any inner replicators that arrived out-of-order
	{
		TArray<TWeakObjectPtr<AEntityReplicator>> InnerReplicators;
		EntityToInnerReplicatorsPendingPostNetInit.RemoveAndCopyValue(EntityServerPath, InnerReplicators);
		for (const TWeakObjectPtr<AEntityReplicator>& InnerReplicator : InnerReplicators)
		{
			if (AEntityReplicator* InnerReplicatorPtr = InnerReplicator.Get())
			{
				CSV_SCOPED_TIMING_STAT_EXCLUSIVE(PostNetInit);
				QUICK_SCOPE_CYCLE_COUNTER(Stat_PostNetInit);
				InnerReplicatorPtr->EntityOwnerPtr = EntityPtr;
				InnerReplicatorPtr->PostNetInit();
			}
		}
	}
}

void AEntityReplicator::Destroyed()
{
	UE_LOGF(LogEntityReplicator, VeryVerbose, "AEntityReplicator::Destroyed %ls, EntityPtr=%ls", *GetNameSafe(this), *EntityPtr.ToString());
	if (InitializePendingReplicatedComponentsHandle.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(InitializePendingReplicatedComponentsHandle);
		}
		InitializePendingReplicatedComponentsHandle.Invalidate();
	}

	Super::Destroyed();
}

bool AEntityReplicator::ShouldClientDestroyWhenNotRelevant()
{
	// TODO: UE-223615 - Destroy as many entities we safely can when they aren't relevant.
	return UE::Net::Private::bDestroyNotRelevantEntitiesOnClient;
}

void AEntityReplicator::OnLostRelevancy()
{
	// TODO: UE-223615 Save state for when this entity becomes relevant again without requiring too much additional replicated state.
	UE_LOGF(LogEntityReplicator, Verbose, "AEntityReplicator::OnLostRelevancy %ls, EntityPtr=%ls, EntityPtr:State=%ls", *GetNameSafe(this), *EntityPtr.ToString(), (EntityPtr.IsPending() ? TEXT("PENDING") : (EntityPtr.IsLoaded() ? TEXT("VALID") : TEXT("INVALID"))));
}

// Used by the UNetDriver when determining which objects need to create destruction infos.
bool AEntityReplicator::IsStaticReplicator()
{
	if (verse::entity* Entity = GetEntity())
	{
		if (Entity->HasAnyFlags(RF_WasLoaded))
		{
			return true;
		}
	}
	return false;
}

void AEntityReplicator::InitializePendingReplicatedComponents()
{
	checkf(bIsNetInitialized, TEXT("InitializePendingReplicatedComponents was called before AEntityReplicator had been initialized!"));

	verse::entity* Entity = GetEntity();
	if (ensure(Entity))
	{
		// Look for the replication_component in the entity first
		verse::replication_component* RepComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
		checkf(RepComponent, TEXT("Expecting the replication component to either exist or be created"))
		
		// Initialize the other components 
		//Note: Deprecated ever since entities don't use the VerseReplicator
		/*for (TObjectPtr<UObject> NewComponent : EntityComponentsPendingInitialization)
		{
			RepComponent->OnDynamicComponentNetInit(CastChecked<verse::component>(NewComponent));
		}*/
	}

	EntityComponentsPendingInitialization.Reset();
	InitializePendingReplicatedComponentsHandle.Invalidate();
}

void AEntityReplicator::InitializeReplicatedEntity(TNotNull<verse::entity*> Entity)
{
	checkf(!GetEntity() || Entity == GetEntity(), TEXT("An other entity had already been replicated!"));

	//Note: Deprecated ever since entities don't use the VerseReplicator
	/*if (verse::entity* EntityOwner = GetEntityOwner())
	{
		FEntityNetworkAccess::SetParent(Entity, EntityOwner);

		verse::replication_component* RepComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
		checkf(RepComponent, TEXT("Expecting the replication component to either exist or be created"))
		RepComponent->OnEntityPostNetInit();
	}*/
	
	// Adding the entity to another entity or a level can rename it, changing the object path. Only cache after.
	EntityPtr = Entity;
}

void AEntityReplicator::DestroyMissingNonDynamicComponents()
{
	// Clean-up any local non-dynamic replicated components that no longer exist on the authority
	if (verse::entity* Entity = GetEntity())
	{
		TArray<TNotNull<verse::component*>> EntityComponentsToDestroy;
		FForEachEntityComponentHelper::ForEachComponent(Entity, [this, &EntityComponentsToDestroy](TNotNull<verse::component*> EntityComponent)
		{
			if (EntityComponent->IsNameStableForNetworking() && EntityComponent->IsSupportedForNetworking() && !NonDynamicEntityComponents.ContainsComponent(EntityComponent))
			{
				EntityComponentsToDestroy.Add(EntityComponent);
			}
			return true;
		});

		for (TNotNull<verse::component*> EntityComponentToDestroy : EntityComponentsToDestroy)
		{
			UE::SceneGraphAPI::DestroyComponent(Entity, EntityComponentToDestroy);
		}
	}
}

#if WITH_EDITOR
void AEntityReplicator::FixupReplicatedSoftObjectPathsForPIE()
{
	// Replicated FSoftObjectPaths will come in including their PIE prefix while playing in PIE eg. UEDPIE_0_
	// The 0 in this prefix means it is the version of this object that is intended to only exist on the server
	// That means the actor that lives on the client will actually find and use the objects on the server
	// This function fixes the issue by stripping any PIE prefix and immediately calling FSoftObjectPath::FixupForPIE
	// This will add the prefix corresponding with the correct GPlayInEditorID for the client, most usually UEDPIE_1_

	UWorld* World = GetWorld();
	if (World && World->WorldType == EWorldType::PIE)
	{
		auto FixupSoftPathOrPtrForPIE = [](auto& SoftPathOrPtr)
		{
			FSoftObjectPath NewPath = FSoftObjectPath(UWorld::RemovePIEPrefix(SoftPathOrPtr.ToString()));
			NewPath.FixupForPIE();
			SoftPathOrPtr = NewPath;
		};

		FixupSoftPathOrPtrForPIE(EntityPtr);
		FixupSoftPathOrPtrForPIE(EntityOwnerPtr);

		// Note: We don't fix-up EntityServerPath or EntityOwnerServerPath as those are supposed to stay as server paths
		//       and are not intended to be directly resolved on the client
	}
}
#endif // WITH_EDITOR

void AEntityReplicator::OnRep_EntityPtr()
{
#if WITH_EDITOR
	FixupReplicatedSoftObjectPathsForPIE();
#endif
}

UFUNCTION()
void AEntityReplicator::OnRep_EntityOwnerPtr()
{
#if WITH_EDITOR
	FixupReplicatedSoftObjectPathsForPIE();
#endif
}

AEntityReplicator_AlwaysRelevant::AEntityReplicator_AlwaysRelevant(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bAlwaysRelevant = true;
}

void AEntityReplicator_AlwaysRelevant::FillReplicationParams(const FFillReplicationParamsContext& Context, FActorReplicationParams& OutParams)
{
	Super::FillReplicationParams(Context, OutParams);

	OutParams.FilterType = FActorReplicationParams::AlwaysRelevant;
}