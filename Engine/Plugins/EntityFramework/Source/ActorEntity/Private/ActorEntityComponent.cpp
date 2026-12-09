// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorEntityComponent.h"
#include "ActorEntityBridge.h"
#include "ActorEntityPrefabComponent.h"
#include "ActorEntitySubsystem.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "EntityReplicationUtil.h"
#include "LevelEntity.h"
#include "Engine/World.h"
#include "Templates/UnrealTemplate.h"
#include "Net/UnrealNetwork.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraph.transform_bridge_origin.gen.h"
#include "TransformEntityComponent.h"
#include "UObject/CoreNet.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActorEntityComponent)

DECLARE_LOG_CATEGORY_EXTERN(LogActorEntityComponent, Log, All);
DEFINE_LOG_CATEGORY(LogActorEntityComponent);

namespace ActorEntityInteropCVars
{
	static bool bExecuteInteropOnClient = false;
	static FAutoConsoleVariableRef CVarbExecuteInteropOnClient
	(
		TEXT("ActorEntityInterop.ExecuteInteropOnClient"),
		bExecuteInteropOnClient,
		TEXT("")
	);
};

namespace ActorEntityInteropPrivate
{
	// A bridge is allowed if a listed class is its entity component class or a subclass of it.
	// This lets bridges for a base class (e.g. verse::component) be created when any subclass is allowed.
	static bool IsInAllowedEntityComponents(const TArray<TSoftClassPtr<UObject>>& AllowedEntityComponents, const TSoftClassPtr<verse::component>& EntityComponentClass)
	{
		return AllowedEntityComponents.ContainsByPredicate([&EntityComponentClass](const TSoftClassPtr<UObject>& AllowedClass)
		{
			return AllowedClass == EntityComponentClass ||
				(AllowedClass.IsLoaded() && AllowedClass->IsChildOf(EntityComponentClass.Get()));
		});
	}

	// A bridge is restricted if its entity component class is a listed class or a subclass of it.
	// Restricting a class must not restrict bridges for its base classes.
	static bool IsInRestrictedEntityComponents(const TArray<TSoftClassPtr<UObject>>& RestrictedEntityComponents, const TSoftClassPtr<verse::component>& EntityComponentClass)
	{
		return RestrictedEntityComponents.ContainsByPredicate([&EntityComponentClass](const TSoftClassPtr<UObject>& RestrictedClass)
		{
			return RestrictedClass == EntityComponentClass ||
				(EntityComponentClass.IsLoaded() && RestrictedClass.IsLoaded() && EntityComponentClass->IsChildOf(RestrictedClass.Get()));
		});
	}

	// An empty allow list allows everything that is not restricted.
	static bool IsEntityComponentAllowed(const TSoftClassPtr<verse::component>& EntityComponentClass, const TArray<TSoftClassPtr<UObject>>& AllowedEntityComponents, const TArray<TSoftClassPtr<UObject>>& RestrictedEntityComponents)
	{
		const bool bAllowed = AllowedEntityComponents.IsEmpty() || IsInAllowedEntityComponents(AllowedEntityComponents, EntityComponentClass);
		return bAllowed && !IsInRestrictedEntityComponents(RestrictedEntityComponents, EntityComponentClass);
	}
}

FActorEntityMappingArrayItem::FActorEntityMappingArrayItem(TNotNull<verse::entity*> InEntity, TNotNull<UObject*> InObject)
	: Entity(InEntity)
	, Object(InObject)
{ }

void FActorEntityMappingArray::Add(TNotNull<verse::entity*> Entity, TNotNull<UObject*> Object)
{
	Entities.Emplace(Entity, Object);
	MarkArrayDirty();
}

void FActorEntityMappingArray::Empty()
{
	Entities.Empty();
	MarkArrayDirty();
}

void FActorEntityMappingArray::PostReplicatedAdd(const TArrayView<int32> AddedIndices, int32 FinalSize)
{
	ReplicatedChangeOrAdd(AddedIndices);
}

void FActorEntityMappingArray::PostReplicatedChange(const TArrayView<int32>& ChangedIndices, int32 FinalSize)
{
	ReplicatedChangeOrAdd(ChangedIndices);
}

void FActorEntityMappingArray::ReplicatedChangeOrAdd(const TArrayView<int32> Indices)
{
	for (int32 Index : Indices)
	{
		if (ensure(Entities.IsValidIndex(Index)))
		{
			verse::entity* Entity = Cast<verse::entity>(Entities[Index].Entity);
			UObject* Object = Entities[Index].Object;
			if (Entity && Object)
			{
				OnReplicatedAdd.Broadcast(Entity, Object);
			}
		}
	}
}

UActorEntityComponent::UActorEntityComponent()
{
	SetIsReplicatedByDefault(true);
}

void UActorEntityComponent::BeginDestroy()
{
	// Never-created components can own bridge claims without owning their root entity's registration.
	if (IsInGameThread() && !HasBeenCreated())
	{
		bDestroyingTransformBridges = true;
		if (UActorEntitySubsystem* Subsystem = UActorEntitySubsystem::Get(this))
		{
			Subsystem->ReleaseTransformBridges(*this);
		}
	}
	Super::BeginDestroy();
}

void UActorEntityComponent::OnComponentCreated()
{
	Super::OnComponentCreated();

	EntityMappingArray.OnReplicatedAdd.AddUObject(this, &UActorEntityComponent::OnEntityReplicatedAdd);

	UWorld* World = GetWorld();
	AActor* OwnerActor = GetOwner();
	UActorEntitySubsystem* InteropSubsystem = UActorEntitySubsystem::Get(this);	
	const FActorEntityInteropRules* InteropRules = (InteropSubsystem && OwnerActor) ? InteropSubsystem->FindInteropRulesForActor(OwnerActor) : nullptr;
	
	const bool HasValidRole = HasAuthority() || ActorEntityInteropCVars::bExecuteInteropOnClient;
	
	if (!World || !OwnerActor || !InteropSubsystem || !InteropRules || InteropRules->ActorEntityConsidered == EConsideredForActorEntityInterop::No || !HasValidRole)
	{
		UE_LOGF(LogActorEntityComponent, Verbose, "UActorEntityComponent::Skipped OwnerActor: %ls", *GetNameSafe(OwnerActor));
		return;
	}

	// On the client, when entity replication is enabled, the authoritative entity arrives via EntityMappingArray replication and is wired up in OnEntityReplicatedAdd.
	if (!HasAuthority() && InteropRules->bEnableEntityReplication)
	{
		UE_LOGF(LogActorEntityComponent, Verbose, "UActorEntityComponent::Deferring to replication on client for OwnerActor: %ls", *GetNameSafe(OwnerActor));
		return;
	}

	verse::simulation_entity* SimEntity = ASimulationEntity::GetSimulationEntity(World, OwnerActor);
	if (!SimEntity)
	{
		UE_LOGF(LogActorEntityComponent, Verbose, "UActorEntityComponent::Skipped OwnerActor (no simulation entity): %ls", *GetNameSafe(OwnerActor));
		return;
	}

	TNotNull<verse::entity*> ActorEntity = InitInteropForRootEntity(OwnerActor, SimEntity, InteropRules->bEnableEntityReplication, InteropRules->ActorEntityConsidered == EConsideredForActorEntityInterop::Partial, InteropRules->AllowedEntityComponents, InteropRules->RestrictedEntityComponents);

	if (InteropRules->ClientActorComponents.Num() > 0)
	{
		TInlineComponentArray<USceneComponent*> SceneComponents(OwnerActor);
		for (USceneComponent* Component : SceneComponents)
		{
			if (Component && !InteropRules->ClientActorComponents.Contains(Component->GetName()))
			{
				ComponentToEntity.Add(Component, ActorEntity);
			}
		}
	}
	
	if (InteropRules->SubEntitiesConsidered == EConsideredForActorEntityInterop::Yes)
	{
		TInlineComponentArray<USceneComponent*> SceneComponents(OwnerActor);
		for (USceneComponent* Component : SceneComponents)
		{
			if (Component && !Component->bIsEditorOnly)
			{
				InitInteropForSubEntity(Component, ActorEntity, InteropRules->bEnableEntityReplication, false, TArray<TSoftClassPtr<UObject>>(), TArray<TSoftClassPtr<UObject>>());
			}
		}
	}
	else if (InteropRules->SubEntitiesConsidered == EConsideredForActorEntityInterop::Partial)
	{
		for (const FSubEntityInteropRules& SubEntityRule : InteropRules->SubEntityRules)
		{
			FProperty* Property = OwnerActor->GetClass()->FindPropertyByName(SubEntityRule.ComponentName);
			if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
			{
				UObject* Object = ObjectProperty->GetObjectPropertyValue_InContainer(OwnerActor);
				USceneComponent* Component = Cast<USceneComponent>(Object);
				if (Component && !Component->bIsEditorOnly)
				{
					InitInteropForSubEntity(Component, ActorEntity, InteropRules->bEnableEntityReplication,  SubEntityRule.Considered == EConsideredForActorEntityInterop::Partial, SubEntityRule.AllowedEntityComponents, SubEntityRule.RestrictedEntityComponents);
				}
			}
		}
	}

	const TArray<TSharedRef<FActorEntityBridge>> BridgesToBind = ActorEntityBridges;
	for (int32 BridgeIndex = 0; BridgeIndex < BridgesToBind.Num(); ++BridgeIndex)
	{
		const TSharedRef<FActorEntityBridge>& Bridge = BridgesToBind[BridgeIndex];
		if ((ActorEntityBridges.IsValidIndex(BridgeIndex) && ActorEntityBridges[BridgeIndex] == Bridge)
			|| ActorEntityBridges.Contains(Bridge))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(Bridge->BridgeName);
			Bridge->Bind();
			if (bDestroyingTransformBridges || !IsValid(this))
			{
				return;
			}
		}
	}
	
	InteropSubsystem->RegisterActorEntity(ActorEntity, this);

	MARK_PROPERTY_DIRTY_FROM_NAME(UActorEntityComponent, EntityMappingArray, this);
}

void UActorEntityComponent::AddEntityToSimulation(bool bDisableTransformReplication)
{
	verse::entity* ActorEntity = GetRootEntity();
	if (!ActorEntity || ActorEntity->IsSimulating())
	{
		return;
	}
	UWorld* World = GetWorld();
	AActor* OwnerActor = GetOwner();
	if (!World || !OwnerActor)
	{
		return;
	}

	auto DisableTransformReplicationFunc = [](TNotNull<verse::entity*> Entity)
	{
		const verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>();
		const verse::replication_component* ReplicationComponent = Entity->GetComponentByType<verse::replication_component>();
		if (TransformComponent && ReplicationComponent && ReplicationComponent->IsReplicationEnabled())
		{
			UE::Net::EntityReplicationUtil::SetSubObjectNetCondition(Entity, TransformComponent, COND_Never);
		}
	};

	verse::simulation_entity* SimEntity = ASimulationEntity::GetSimulationEntity(World, OwnerActor);
	if (!SimEntity)
	{
		return;
	}
	TNotNull<ALevelEntity*> LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(OwnerActor->GetLevel());
	if (LevelEntity->HasActorRegisteredAllComponents())
	{
		UE::SceneGraphAPI::AddEntity(SimEntity, ActorEntity);

		if (bDisableTransformReplication)
		{
			DisableTransformReplicationFunc(ActorEntity);
		}
	}
	else
	{
		// Entities are added to the world by the entity level in ALevelEntity::PreRegisterAllComponents().
		// Attempting to add an entity here before that function has been called will lead to an error with the logic that syncs entities with their AEntityActors.
		// All that is due to be rework but for now we just delay any additions for the purpose of interop until after component registration of the entity level.
		TWeakObjectPtr<ALevelEntity> WeakLevelEntity(LevelEntity);
		TWeakObjectPtr<verse::entity> WeakSimEntity(SimEntity);
		TStrongObjectPtr<verse::entity> StrongEntity(ActorEntity);
		PostRegisterLevelEntityHandle = World->AddOnPostRegisterAllActorComponentsHandler(FOnPostRegisterAllActorComponents::FDelegate::CreateWeakLambda(this,
			[this, WeakLevelEntity, WeakSimEntity, StrongEntity, bDisableTransformReplication, DisableTransformReplicationFunc](AActor* Actor)
			{
				bool triggered = false;
				if (Actor && (Actor == WeakLevelEntity.Get()) && RootEntity.IsValid() && WeakSimEntity.Get() && StrongEntity.Get())
				{
					UE::SceneGraphAPI::AddEntity(WeakSimEntity.Get(), StrongEntity.Get());

					if (bDisableTransformReplication)
					{
						DisableTransformReplicationFunc(StrongEntity.Get());
					}
					triggered = true;
				}
				if (triggered || !WeakLevelEntity.IsValid() || !WeakSimEntity.IsValid())
				{
					if (UWorld* World = GetWorld())
					{
						World->RemoveOnPostRegisterAllActorComponentsHandler(PostRegisterLevelEntityHandle);
					}
					PostRegisterLevelEntityHandle.Reset();
				}
			}));
	}
}

void UActorEntityComponent::SetRemoveEntityOnDestruction(bool bInRemoveEntityOnDestruction)
{
	bRemoveEntityOnDestruction = bInRemoveEntityOnDestruction;
	MARK_PROPERTY_DIRTY_FROM_NAME(UActorEntityComponent, bRemoveEntityOnDestruction, this);
}

TOptional<Etransform_bridge_origin> UActorEntityComponent::GetReplicatedDefaultTransformOrigin() const
{
	switch (DefaultTransformOrigin)
	{
	case EReplicatedTransformBridgeOrigin::Center:
		return Etransform_bridge_origin::Center;
	case EReplicatedTransformBridgeOrigin::Ground:
		return Etransform_bridge_origin::Ground;
	case EReplicatedTransformBridgeOrigin::Unset:
	default:
		return TOptional<Etransform_bridge_origin>();
	}
}

void UActorEntityComponent::SetReplicatedDefaultTransformOrigin(Etransform_bridge_origin Origin)
{
	EReplicatedTransformBridgeOrigin NewOrigin = EReplicatedTransformBridgeOrigin::Unset;
	switch (Origin)
	{
	case Etransform_bridge_origin::Center:
		NewOrigin = EReplicatedTransformBridgeOrigin::Center;
		break;
	case Etransform_bridge_origin::Ground:
		NewOrigin = EReplicatedTransformBridgeOrigin::Ground;
		break;
	default:
		ensureMsgf(false, TEXT("Unhandled Etransform_bridge_origin value: %u"), static_cast<uint8>(Origin));
		return;
	}

	if (DefaultTransformOrigin != NewOrigin)
	{
		DefaultTransformOrigin = NewOrigin;
		MARK_PROPERTY_DIRTY_FROM_NAME(UActorEntityComponent, DefaultTransformOrigin, this);
	}
}

void UActorEntityComponent::OnRep_DefaultTransformOrigin()
{
	OnDefaultTransformOriginChanged.Broadcast();
}

#if WITH_EDITOR
void UActorEntityComponent::PostEditUndo()
{
	// Undo may skip OnComponentCreated; reopen before Super can register, but never during teardown.
	if (!bInComponentDestruction && IsValid(this) && !HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed))
	{
		bDestroyingTransformBridges = false;
	}
	Super::PostEditUndo();
}
#endif

void UActorEntityComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (bDestroyingTransformBridges)
	{
		return;
	}
#if WITH_EDITOR
	TGuardValue<bool> DestructionGuard(bInComponentDestruction, true);
#endif
	bDestroyingTransformBridges = true;
	UActorEntitySubsystem* TransformPolicySubsystem = UActorEntitySubsystem::Get(this);
	TArray<TSharedRef<FActorEntityBridge>> Bridges = MoveTemp(ActorEntityBridges);
	Super::OnComponentDestroyed(bDestroyingHierarchy);

	for (const TSharedRef<FActorEntityBridge>& Bridge : Bridges)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(Bridge->BridgeName);
		Bridge->UnBind();
	}
	if (TransformPolicySubsystem)
	{
		// Weak owner lookups fail once GC marks this component unreachable.
		TransformPolicySubsystem->ReleaseTransformBridges(*this);
	}

	if (verse::entity* Entity = RootEntity.Get())
	{
		UWorld* World = GetWorld() ? GetWorld() : (Entity->GetWorld() ? Entity->GetWorld() : Entity->UObject::GetWorld());
		if (ensureMsgf(World, TEXT("Could not find a world, interop entity will not be removed.")))
		{
			// When tearing down, the ASimulationEntity might already be torn down,
			// so we do not want to fetch it just to remove the associated entity.
			if (!World->bIsTearingDown)
			{
				if (UActorEntitySubsystem* InteropSubsystem = UActorEntitySubsystem::Get(this))
				{
					InteropSubsystem->UnregisterActorEntity(Entity);
				}

				if (bRemoveEntityOnDestruction)
				{
					Entity->RemoveFromParent();
				}

				World->RemoveOnPostRegisterAllActorComponentsHandler(PostRegisterLevelEntityHandle);
			}
		}
		PostRegisterLevelEntityHandle.Reset();
	}

	EntityMappingArray.Empty();
	ActorEntityBridges.Empty();
	RootEntity.Reset();
	ComponentToEntity.Empty();
}

TNotNull<verse::entity*> UActorEntityComponent::CreateInteropEntity(UObject* Outer, FName Name, bool bEnableEntityReplication) const
{
	AActor* OwnerActor = GetOwner();
	check(OwnerActor);
	verse::entity* Entity = nullptr;
	UActorEntityPrefabComponent* PrefabComponent = OwnerActor->GetComponentByClass<UActorEntityPrefabComponent>();
	if (PrefabComponent)
	{
		Entity = PrefabComponent->CreateEntity(Outer, Name, bEnableEntityReplication);
	}
	else
	{
		// Name comes from the actor's label or a component name, which can contain spaces and other characters entity
		// names don't allow, so make it a legal entity name, as entity creation does elsewhere.
		const FName EntityName = UE::EntityNameHelpers::MakeValidEntityName(Name);
		Entity = NewObject<verse::entity>(Outer, MakeUniqueObjectName(Outer, verse::entity::StaticClass(), EntityName), RF_Transactional);
		if (verse::replication_component* ReplicationComponent = Entity->GetOrCreateComponentByType<verse::replication_component>())
		{
			ReplicationComponent->SetReplicationEnabled(bEnableEntityReplication);
		}
	}
	check(Entity);

	return Entity;
}

TNotNull<verse::entity*> UActorEntityComponent::InitInteropForRootEntity(TNotNull<AActor*> Actor, TNotNull<UObject*> Outer, bool bEnableEntityReplication, bool bRestrictComponents, const TArray<TSoftClassPtr<UObject>>& AllowedEntityComponents, const TArray<TSoftClassPtr<UObject>>& RestrictedEntityComponents)
{
	TNotNull<verse::entity*> ActorEntity = RootEntity.IsValid() ? TNotNull<verse::entity*>(RootEntity.Get()) : CreateInteropEntity(Outer, *Actor->GetActorNameOrLabel(), bEnableEntityReplication);
	constexpr ENetMode LoggingNetMode = NM_DedicatedServer;
	ECreateBridgesBehavior CreateBridgeBehavior = (bRestrictComponents ? ECreateBridgesBehavior::ForAllowedComponents : ECreateBridgesBehavior::All);
	TArray<TSharedRef<FActorEntityBridge>> NewBridges = CreateBridgesForEntity(ActorEntity, Actor, CreateBridgeBehavior, AllowedEntityComponents, RestrictedEntityComponents, LoggingNetMode);
	ActorEntityBridges.Append(MoveTemp(NewBridges));

	EntityMappingArray.Add(ActorEntity, Actor);
	RootEntity = ActorEntity;

	UE_LOGF(LogActorEntityComponent, Verbose, "UActorEntityComponent::InitInteropForRootEntity %ls <-> %ls", *ActorEntity->GetName(), *Actor->GetName());

	return ActorEntity;
}

TNotNull<verse::entity*> UActorEntityComponent::InitInteropForSubEntity(TNotNull<USceneComponent*> Component, TNotNull<verse::entity*> ParentEntity, bool bEnableEntityReplication, bool bRestrictComponents, const TArray<TSoftClassPtr<UObject>>& AllowedEntityComponents, const TArray<TSoftClassPtr<UObject>>& RestrictedEntityComponents)
{
	TNotNull<verse::entity*> ComponentEntity = CreateInteropEntity(ParentEntity, *Component->GetName(), bEnableEntityReplication);
	ParentEntity->AddEntitiesNative({ComponentEntity});

	constexpr ENetMode LoggingNetMode = NM_DedicatedServer;
	ECreateBridgesBehavior CreateBridgeBehavior = (bRestrictComponents ? ECreateBridgesBehavior::ForAllowedComponents : ECreateBridgesBehavior::All);
	TArray<TSharedRef<FActorEntityBridge>> NewBridges = CreateBridgesForEntity(ComponentEntity, Component, CreateBridgeBehavior, AllowedEntityComponents, RestrictedEntityComponents, LoggingNetMode);
	ActorEntityBridges.Append(MoveTemp(NewBridges));

	EntityMappingArray.Add(ComponentEntity, Component);
	ComponentToEntity.Add(Component, ComponentEntity);

	UE_LOGF(LogActorEntityComponent, Verbose, "UActorEntityComponent::InitInteropForSubEntity Mapping %ls <-> %ls", *ComponentEntity->GetName(), *Component->GetName());

	return ComponentEntity;
}

TArray<TSharedRef<FActorEntityBridge>> UActorEntityComponent::CreateBridgesForEntity(TNotNull<verse::entity*> Entity, TNotNull<UObject*> Object, ECreateBridgesBehavior CreateBehavior, const TArray<TSoftClassPtr<UObject>>& AllowedEntityComponents, const TArray<TSoftClassPtr<UObject>>& RestrictedEntityComponents, ENetMode LoggingNetMode)
{
	TArray<TSharedRef<FActorEntityBridge>> NewBridges;

	if (UActorEntitySubsystem* InteropSubsystem = UActorEntitySubsystem::Get(this))
	{
		for (const UActorEntitySubsystem::FBridgeMappingInfo& BridgeInfo : InteropSubsystem->GetBridgeMappingInfo())
		{
			if (Object->GetClass()->IsChildOf(BridgeInfo.ActorObjectClass.Get()))
			{
				bool bCreateBridge = false;
				if (CreateBehavior == ECreateBridgesBehavior::All)
				{
					bCreateBridge = true;
				}
				else if (CreateBehavior == ECreateBridgesBehavior::ForAllowedComponents)
				{
					if (ActorEntityInteropPrivate::IsEntityComponentAllowed(BridgeInfo.EntityComponentClass, AllowedEntityComponents, RestrictedEntityComponents))
					{
						bCreateBridge = true;
						UE_LOGF(LogActorEntityComponent, Verbose, "%s: Creating entitycomponent of type %ls for object %ls (type: %ls)",
							(LoggingNetMode == NM_Client ? "CLIENT" : "SERVER"), *BridgeInfo.EntityComponentClass.ToString(), *Object->GetName(), *Object->GetClass()->GetName());
					}
				}
				else if (CreateBehavior == ECreateBridgesBehavior::ForExistingComponents)
				{
					bCreateBridge = (Entity->GetComponentByType(BridgeInfo.EntityComponentClass.Get()) != nullptr);
				}

				if (bCreateBridge)
				{
					TSharedRef<FActorEntityBridge> NewBridge = BridgeInfo.FactoryFunction(Object, Entity);
					NewBridge->Owner = BridgeInfo.Owner;
					NewBridge->ActorEntityComponent = this;
					NewBridge->BridgeName = BridgeInfo.EntityComponentClass.ToSoftObjectPath().GetAssetFName();
					NewBridges.Add(MoveTemp(NewBridge));
				}
				else
				{
					UE_LOGF(LogActorEntityComponent, Verbose, "%s: Will not create entitycomponent of type %ls for object %ls (type: %ls)",
						(LoggingNetMode == NM_Client ? "CLIENT" : "SERVER"), *BridgeInfo.EntityComponentClass.ToString(), *Object->GetName(), *Object->GetClass()->GetName());
				}
			}
		}
	}

	return NewBridges;
}

void UActorEntityComponent::RemoveBridgesForOwner(const TWeakObjectPtr<const UObject>& Owner)
{
	TArray<TSharedRef<FActorEntityBridge>> RemovedBridges;
	ActorEntityBridges.RemoveAll([&](const TSharedRef<FActorEntityBridge>& Bridge)
	{
		if (Bridge->Owner.HasSameIndexAndSerialNumber(Owner))
		{
			RemovedBridges.Add(Bridge);
			return true;
		}
		return false;
	});
	for (const TSharedRef<FActorEntityBridge>& Bridge : RemovedBridges)
	{
		Bridge->UnBind();
	}
}

verse::entity* UActorEntityComponent::GetRootEntity() const
{
	return RootEntity.Get();
}

void UActorEntityComponent::SetRootEntity(TNotNull<verse::entity*> Entity)
{
	RootEntity = Entity;
}

void UActorEntityComponent::SetActorStateAuthoritative(bool bInIsActorStateAuthoritative)
{
	bIsActorStateAuthoritative = bInIsActorStateAuthoritative;
	MARK_PROPERTY_DIRTY_FROM_NAME(UActorEntityComponent, bIsActorStateAuthoritative, this);
}

bool UActorEntityComponent::IsActorStateAuthoritative() const
{
	return bIsActorStateAuthoritative;
}

verse::entity* UActorEntityComponent::GetEntityForComponent(const USceneComponent* Component) const
{
	const TWeakObjectPtr<verse::entity>* Entity = ComponentToEntity.Find(Component);
	return Entity ? Entity->Get() : nullptr;
}

USceneComponent* UActorEntityComponent::GetComponentForEntity(const verse::entity* Entity) const
{
	for (auto& ComponentEntityPair : ComponentToEntity)
	{
		if (ComponentEntityPair.Value.Get() == Entity)
		{
			return ComponentEntityPair.Key.Get();
		}
	}

	return nullptr;
}

bool UActorEntityComponent::HasAuthority() const
{
	AActor* Owner = GetOwner();
	return Owner && Owner->HasAuthority();
}

void UActorEntityComponent::OnEntityReplicatedAdd(TNotNull<verse::entity*> Entity, TNotNull<UObject*> Object)
{
	TArray<TSharedRef<FActorEntityBridge>> NewBridges;
	const bool bIsRootMapping = (Object == GetOwner());

	UActorEntitySubsystem* InteropSubsystem = UActorEntitySubsystem::Get(this);
	if (InteropSubsystem)
	{
		const AActor* Actor = Cast<AActor>(Object);
		const FActorEntityInteropRules* InteropRules = Actor ? InteropSubsystem->FindInteropRulesForActor(Actor) : nullptr;

		if (bIsRootMapping && InteropRules)
		{
			// Only create the transform component if it was created on the server and not replicated.
			const bool bServerCreatesRootTransform =
				(InteropRules->ActorEntityConsidered == EConsideredForActorEntityInterop::Yes) ||
				(InteropRules->ActorEntityConsidered == EConsideredForActorEntityInterop::Partial &&
					ActorEntityInteropPrivate::IsEntityComponentAllowed(verse::transform_component::StaticClass(), InteropRules->AllowedEntityComponents, InteropRules->RestrictedEntityComponents));
			if (InteropRules->bDisableRootEntityTransformReplication && bServerCreatesRootTransform)
			{
				Entity->GetOrCreateComponentByType<verse::transform_component>();
			}

			// ClientActorComponents handling is server-only state that doesn't replicate, so the client must reproduce the same ComponentToEntity mappings locally.
			if (InteropRules->ClientActorComponents.Num() > 0)
			{
				TInlineComponentArray<USceneComponent*> SceneComponents(GetOwner());
				for (USceneComponent* Component : SceneComponents)
				{
					if (Component && !InteropRules->ClientActorComponents.Contains(Component->GetName()))
					{
						ComponentToEntity.Add(Component, Entity);
					}
				}
			}
		}

		// Optionally create bridges. For the root we require InteropRules, similar to InitInteropForRootEntity
		if (!bIsRootMapping || InteropRules)
		{
			if (bIsRootMapping)
			{
				if (InteropRules->ActorEntityConsidered != EConsideredForActorEntityInterop::No)
				{
					const ECreateBridgesBehavior CreateBehavior = (InteropRules->ActorEntityConsidered == EConsideredForActorEntityInterop::Yes ? ECreateBridgesBehavior::All : ECreateBridgesBehavior::ForAllowedComponents);
					NewBridges = CreateBridgesForEntity(Entity, Object, CreateBehavior, InteropRules->AllowedEntityComponents, InteropRules->RestrictedEntityComponents, NM_Client);
				}
			}
			else
			{
				NewBridges = CreateBridgesForEntity(Entity, Object, ECreateBridgesBehavior::ForExistingComponents, {}, {}, NM_Client);
			}
		}
	}

	if (NewBridges.IsEmpty())
	{
		UE_LOGF(LogActorEntityComponent, Verbose, "CLIENT: Will not create any entitycomponents for object %ls (type: %ls)",
			*Object->GetName(), *Object->GetClass()->GetName());
	}
	else
	{
		const int32 FirstNewBridgeIndex = ActorEntityBridges.Num();
		ActorEntityBridges.Append(NewBridges);
		for (int32 BridgeIndex = 0; BridgeIndex < NewBridges.Num(); ++BridgeIndex)
		{
			const TSharedRef<FActorEntityBridge>& NewBridge = NewBridges[BridgeIndex];
			const int32 LiveBridgeIndex = FirstNewBridgeIndex + BridgeIndex;
			if ((ActorEntityBridges.IsValidIndex(LiveBridgeIndex) && ActorEntityBridges[LiveBridgeIndex] == NewBridge)
				|| ActorEntityBridges.Contains(NewBridge))
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(NewBridge->BridgeName);
				NewBridge->Bind();
				if (bDestroyingTransformBridges || !IsValid(this))
				{
					return;
				}
			}
		}
	}

	if (bIsRootMapping)
	{
		// Root mapping: adopt the replicated entity as our RootEntity and register the reverse lookup so FindActorForEntity/FindEntityForActor resolve correctly on the client.
		UE_LOGF(LogActorEntityComponent, Verbose, "CLIENT: adopting replicated root Entity %ls for Owner %ls", *Entity->GetName(), *Object->GetName());
		RootEntity = Entity;
		if (InteropSubsystem)
		{
			InteropSubsystem->RegisterActorEntity(Entity, this);
		}
	}
	else if (USceneComponent* SceneComponent = Cast<USceneComponent>(Object))
	{
		UE_LOGF(LogActorEntityComponent, Verbose, "CLIENT: adding a mapping between SceneComponent %ls to Entity %ls", *SceneComponent->GetName(), *Entity->GetName());
		ComponentToEntity.Add(SceneComponent, Entity);
	}
}

void UActorEntityComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams SharedParams;
	SharedParams.bIsPushBased = true;

	DOREPLIFETIME_WITH_PARAMS_FAST(UActorEntityComponent, bIsActorStateAuthoritative, SharedParams);
	DOREPLIFETIME_WITH_PARAMS_FAST(UActorEntityComponent, DefaultTransformOrigin, SharedParams);
	DOREPLIFETIME_WITH_PARAMS_FAST(UActorEntityComponent, EntityMappingArray, SharedParams);
	DOREPLIFETIME_WITH_PARAMS_FAST(UActorEntityComponent, bRemoveEntityOnDestruction, SharedParams);
}
