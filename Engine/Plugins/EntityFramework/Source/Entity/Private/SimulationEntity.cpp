// Copyright Epic Games, Inc. All Rights Reserved.

#include "SimulationEntity.h"

#include "AutoRTFM.h"
#include "Component.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EntityPlayspaceRegistryBase.h"
#include "EntityReInstancingHelpers.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntitySubsystem.h"
#include "SimulationLifetimeComponent.h"

#include "Entity.gen.h"
#include "SceneGraph.simulation_entity.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimulationEntity)

#define LOCTEXT_NAMESPACE "SimulationEntity"

DEFINE_LOG_CATEGORY(LogSimulationEntity);

static TAutoConsoleVariable<int32> CVarEntityBlockSimulationEntityParentGetter(TEXT("entity.fortnite.BlockSimulationEntityParentGetter"), 1, TEXT("This will block the parent getter of simulation entities to prevent users from easily breaking out of the current lifetime scope."), ECVF_Default);

namespace UE::SimulationEntityStatics
{
	bool bAllowCustomSimulationEntities = false;
	static FAutoConsoleVariableRef CVarAllowCustomSimulationEntities(
		TEXT("SimulationEntity.AllowCustomSimulationEntities"),
		bAllowCustomSimulationEntities,
		TEXT("If true, you can create custom simulation entity prefabs and assign them to the level entity as a sim entity override for that level.")
	);

#if !UE_BUILD_SHIPPING
	static FAutoConsoleCommandWithWorldArgsAndOutputDevice CmdDumpSimulationEntityStats(
		TEXT("SceneGraph.DumpSimulationEntityStats"),
		TEXT("Iterates through all entities inside the simulation entity hierarchy and build statistics to send to the output device."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice)
			{
				using namespace verse;
				// Both can legitimately be null: the console delegate passes a null world outside a world context,
				// and a world without a simulation entity actor has no root to walk.
				if (World == nullptr)
				{
					OutputDevice.Log(TEXT("No world context; run this from a world's console."));
					return;
				}

				simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(World);
				if (RootSim == nullptr)
				{
					OutputDevice.Logf(TEXT("World '%s' has no root simulation entity."), *GetNameSafe(World));
					return;
				}

				int32 NumEntities = 0;
				TMap<TObjectPtr<UClass>, int32> ComponentStats;
				FForEachEntityHelper::ForEachEntityAndDescendants(RootSim, [&NumEntities, &ComponentStats](TNotNull<entity*> Entity)
					{
						NumEntities++;
						FForEachEntityComponentHelper::ForEachComponent(Entity, [&ComponentStats](TNotNull<component*> Component)
							{
								int32& Count = ComponentStats.FindOrAdd(Component->GetClass());
								Count++;
								return /*bContinue*/true;
							});
						return /*bContinue*/true;
					});

				// Sorted by class name so two dumps compare line by line.
				ComponentStats.KeySort([](const UClass& A, const UClass& B)
					{
						return A.GetName() < B.GetName();
					});

				TStringBuilder<1024> StatsBuilder;
				StatsBuilder << TEXT("SceneGraph statistics for world: ") << GetNameSafe(World) << TEXT("\n");
				StatsBuilder << TEXT("Entities count: ") << NumEntities << TEXT("\n");
				for (const TTuple<TObjectPtr<UClass>, int32>& ComponentStat : ComponentStats)
				{
					StatsBuilder << ComponentStat.Key->GetName() << TEXT(": ") << ComponentStat.Value << TEXT("\n");
				}
				OutputDevice.Log(StatsBuilder.ToString());
			}
		));
#endif // !UE_BUILD_SHIPPING
}

namespace verse
{

SIMULATION_ENTITY_IMPL();

simulation_entity::simulation_entity()
{
#if WITH_EDITOR
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		if (UE::SimulationEntityStatics::bAllowCustomSimulationEntities)
		{
			// The CLASS_Hidden flag gets applied when this class is compiled. For cooked UEFN this occurs at cook time.
			// This means we can't use the cvar to influence whether the flag gets hidden in the first place.
			// We want to provide some early internal only functionality to allow internal project to iterate with subsims, guarded behind an editor CVar.
			// We should remove this once we flesh out the public facing plan for subsims.
			UClass* ThisClass = GetClass();
			check(ThisClass);
			ThisClass->ClassFlags &= ~CLASS_Hidden;
		}
	}
#endif // WITH_EDITOR
}

TOptional<TNonNullPtr<entity>> simulation_entity::GetParent()
{
	if (CVarEntityBlockSimulationEntityParentGetter.GetValueOnGameThread())
	{
		// GetParent on simulation_entity will always return a nullopt to prevent easily breaking out of a simulation.
		return NullOpt;
	}
	return Super::GetParent();
}

void simulation_entity::SetParentInternal(entity* InParent)
{
#if WITH_EDITOR
	if (UE::SceneGraphUtil::IsAuthoringEntityData(this))
	{
		Super::SetParentInternal(InParent);
	}
	else
#endif // WITH_EDITOR 
	{
		// Allow re-parenting only if it is not the root simulation entity (if outer is not an ASimulationEntity)
		if (Cast<ASimulationEntity>(GetOuter()) == nullptr)
		{
			const bool bWillOuterChange = (InParent != nullptr && GetOuter() != InParent);

			Super::SetParentInternal(InParent);
			
			if (bWillOuterChange)
			{
				// This sim can no longer be stable since it changed Outer.
				bForceNetStable = false;
			}
		}
		else if (!ensureMsgf(InParent == nullptr, TEXT("Reparenting of the root simulation entity(%s:0x%p) is not allowed"), *GetName(), this))
		{
			UE_LOGF(LogSimulationEntity, Error, "Reparenting of the root simulation entity(%ls:0x%p) is not allowed", *GetName(), this);
		}
	}
}

void simulation_entity::ForceNetStable()
{
	checkf(!IsSimulating(), TEXT("A simulation can only be forced net stable when it's not simulating"));
	bForceNetStable = true;
}

bool simulation_entity::SendDownNative(TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim)
{
	if (bOriginIsExternalSim && !bCanReceiveExternalSceneEvents)
	{
		return false;
	}

	return Super::SendDownNative(SceneEvent, bOriginIsExternalSim);
}

bool simulation_entity::SendUpNative(TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim)
{
	if (bOriginIsExternalSim && !bCanReceiveExternalSceneEvents)
	{
		return false;
	}

	return Super::SendUpNative(SceneEvent, bOriginIsExternalSim);
}

}

namespace SimulationEntity
{

template<bool ReturnInEntityIfSimulationEntity>
verse::simulation_entity* GetSimulationEntityImpl(verse::entity* InEntity)
{
	if (InEntity == nullptr)
	{
		return nullptr;
	}

	if constexpr (ReturnInEntityIfSimulationEntity)
	{
		if (verse::simulation_entity* InEntitySimulationEntity = Cast<verse::simulation_entity>(InEntity))
		{
			return InEntitySimulationEntity;
		}
	}

	verse::simulation_entity* SimulationEntityOut = nullptr;
	FForEachEntityHelper::ForEachAncestorEntity(InEntity, [&SimulationEntityOut](TNotNull<verse::entity*> ParentEntity) {
		if (verse::simulation_entity* FoundSimulationEntity = Cast<verse::simulation_entity>(ParentEntity))
		{
			SimulationEntityOut = FoundSimulationEntity;
			return false;
		}

		return true;
		});

	return SimulationEntityOut;
}

} // namespace SimulationEntity

ASimulationEntity::ASimulationEntity()
{
	bReplicates = true;
	bAlwaysRelevant = true;
#if WITH_EDITORONLY_DATA
	bIsSpatiallyLoaded = false;
#endif
}

void ASimulationEntity::PostLoad()
{
	Super::PostLoad();

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		ConstructSimulationEntity();
	}
}

void ASimulationEntity::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_NeedPostLoad))
	{
		ConstructSimulationEntity();
	}
}

void ASimulationEntity::ConstructSimulationEntity()
{
	verse::simulation_entity* NewSimEntity = NewObject<verse::simulation_entity>(this, TEXT("SimulationEntity"), RF_Transient);
	NewSimEntity->ForceNetStable();
	SimulationEntity = NewSimEntity;
	SimulationEntity->ClearFlags(RF_Transactional);

	// Make sure a replication component exists on the simulation entity since it will be responsible for creating the stable ActorReplicator on the client before replication occurs.
	verse::replication_component* StableReplicatedComponent = NewObject<verse::replication_component>(NewSimEntity, FName(TEXT("replication_component")), RF_Transactional);
	NewSimEntity->AddComponentsNative({StableReplicatedComponent});
	
#if WITH_EDITOR
	ObjectReplaceHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddUObject(this, &ASimulationEntity::HandleObjectsReplaced);
	ObjectsReInstantiatedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddUObject(this, &ASimulationEntity::HandleObjectsReInstantiated);
#endif // WITH_EDITOR
}

void ASimulationEntity::BeginDestroy()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectReplaceHandle);
	FCoreUObjectDelegates::OnObjectsReinstanced.Remove(ObjectsReInstantiatedHandle);
#endif // WITH_EDITOR

	Super::BeginDestroy();
}

void ASimulationEntity::SetupSimulationEntity()
{
	// Lookup entity component classes from config. Create them if they don't already exist.
	LoadDefaultComponents();

	// This pattern is not nice, should ideally be done by composition in actual data instead.
	UEntityPlayspaceRegistryBase::SetupSimulationEntity(this, GetSimulationEntity());
}

void ASimulationEntity::LoadDefaultComponents()
{
	if (DefaultComponentClasses.Num() == 0 && DefaultComponentClassNames.Num() > 0)
	{
		verse::simulation_entity* SimEntity = CastChecked<verse::simulation_entity>(SimulationEntity);
		for (FString EntityRegistryClassName : DefaultComponentClassNames)
		{
			UClass* LoadedClass = LoadClass<verse::component>(NULL, *EntityRegistryClassName, NULL, LOAD_None, NULL);
			
			if (LoadedClass == nullptr)
			{
				UE_LOGF(LogSimulationEntity, Error, "Failed to load class '%ls'", *EntityRegistryClassName);
				continue;
			}

			DefaultComponentClasses.Add(LoadedClass);

			if (!SimEntity->HasComponentOfType(LoadedClass))
			{
				verse::component* NewComp = NewObject<verse::component>(SimEntity, LoadedClass, NAME_None, RF_NoFlags);
				SimEntity->AddComponentsNative({ NewComp });
			}
		}
	}
}

void ASimulationEntity::PreRegisterAllComponents()
{
	Super::PreRegisterAllComponents();

	if (bSuspendWorldNotification)
	{
		return;
	}

	// Save classes pointer here, needed during re-instantiation as Cast isn't working on old instances because verse compiler replaces them completely.
	SavedEntityClass = verse::entity::StaticClass();
	SavedEntityComponentClass = verse::component::StaticClass();

	SetupSimulationEntity();

	// @Todo: Ideally this would have been called in the PostLoad, but we cannot call verse code during postload...
	if (!bInitialized)
	{
		GetSimulationEntity()->Initialize(nullptr);
		bInitialized = true;
	}

	if (!bAddedToScene)
	{
		UWorld* World = GetWorld();
		checkf(World, TEXT("Expecting the world to be valid at this point"));

		GetSimulationEntity()->AddedToScene(World);
		bAddedToScene = true;
	}

	if (!bStartedSimulation)
	{
		if (HasActorBegunPlay())
		{
			StartSimulationInternal();
		}
	}
}

void ASimulationEntity::UnregisterAllComponents(bool bForReregister)
{
	Super::UnregisterAllComponents(bForReregister);

	if (bSuspendWorldNotification)
	{
		return;
	}

	if (bStartedSimulation)
	{
		EndSimulationInternal();
	}

	if (bAddedToScene)
	{
		// Use the world assigned to the simulation entity since the actor world can be invalid (e.g., when performing world cleanup)
		if (UWorld* World = GetSimulationEntity()->GetWorld())
		{
			GetSimulationEntity()->RemovingFromScene(World);
		}
		bAddedToScene = false;
	}

	if (bInitialized)
	{
		GetSimulationEntity()->Uninitialize();
		bInitialized = false;
	}
}

void ASimulationEntity::BeginPlay()
{
	Super::BeginPlay();

	if (!bStartedSimulation)
	{
		StartSimulationInternal();
	}
}

void ASimulationEntity::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Note: We might have already ended play if UnregisterAllComponents was called before EndPlay
	if (bStartedSimulation)
	{
		EndSimulationInternal();
	}

	Super::EndPlay(EndPlayReason);
}

void ASimulationEntity::OnReplicationStartedForIris(const FOnReplicationStartedParams& Params)
{
	Super::OnReplicationStartedForIris(Params);

	StartReplicationForSimulatingEntities();
}

void ASimulationEntity::StartReplicationForSimulatingEntities()
{
	if (!bStartedSimulation)
	{
		return;
	}

	auto StartReplicationPostBeginSim = [](TNotNull<verse::entity*> Entity) -> bool 
	{
		// An entity that was initialized while the world was not replicating has no replication component yet.
		verse::replication_component* ReplicationComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
		if (ReplicationComponent == nullptr || !ReplicationComponent->IsReplicationEnabled())
		{
			return false;
		}

		UE::Net::FRootSimNetAccess::StartReplicationPostBeginSim(ReplicationComponent);
		return true;
	};

	// Start by replicating our sim_entity
	if (!StartReplicationPostBeginSim(GetSimulationEntity()))
	{
		return;
	}

	FForEachEntityHelper::VisitDescendants(GetSimulationEntity(), [&](TNotNull<verse::entity*> Entity)
	{
		// We can skip children of entities when their parent is not replicated
		return StartReplicationPostBeginSim(Entity) ? FForEachEntityHelper::EControlFlow::StepInto : FForEachEntityHelper::EControlFlow::StepOver;
	});
}

void ASimulationEntity::StopReplicationForSimulatingEntities()
{
	if (!bStartedSimulation)
	{
		return;
	}

	auto StopReplicationPostBeginSim = [](TNotNull<verse::entity*> Entity) -> bool 
	{
		// Ignore non-replicated entities
		verse::replication_component* ReplicationComponent = Entity->GetComponentByType<verse::replication_component>();
		if (ReplicationComponent == nullptr || !ReplicationComponent->IsReplicationEnabled())
		{
			return false;
		}

		UE::Net::FRootSimNetAccess::StopReplicationDuringSim(ReplicationComponent);
		return true;
	};

	// Stop the sim_entity first
	if (!StopReplicationPostBeginSim(GetSimulationEntity()))
	{
		return;
	}

	FForEachEntityHelper::VisitDescendants(GetSimulationEntity(), [&](TNotNull<verse::entity*> Entity)
	{
		// We can skip children of entities when their parent is not replicated
		return StopReplicationPostBeginSim(Entity) ? FForEachEntityHelper::EControlFlow::StepInto : FForEachEntityHelper::EControlFlow::StepOver;
	});
}

void ASimulationEntity::OnStopReplicationForIris(const FOnStopReplicationParams& Params)
{
	Super::OnStopReplicationForIris(Params);

	//TODO: Test if we need to trigger StopReplication on child entities. If EndSimulation was always done before it's not required
}

void ASimulationEntity::StartSimulationInternal()
{
	if (GetWorld() && !GetWorld()->IsActorTickAndUserCallbacksEnabled())
	{
		return;
	}

	GetSimulationEntity()->BeginSimulation();
	bStartedSimulation = true;
}

void ASimulationEntity::EndSimulationInternal()
{
	if (GetWorld() && !GetWorld()->IsActorTickAndUserCallbacksEnabled())
	{
		return;
	}

	GetSimulationEntity()->EndSimulation();
	bStartedSimulation = false;
}

#if WITH_EDITOR

void ASimulationEntity::PreEditChange(FProperty* PropertyAboutToChange)
{
	const bool bResumeWorldNotification = !bSuspendWorldNotification;
	bSuspendWorldNotification = true;
	Super::PreEditChange(PropertyAboutToChange);
	if (bResumeWorldNotification)
	{
		bSuspendWorldNotification = false;
	}
}

void ASimulationEntity::PreEditChange(FEditPropertyChain& PropertyChainAboutToChange)
{
	bSuspendWorldNotification = true;
	Super::Super::PreEditChange(PropertyChainAboutToChange);
	bSuspendWorldNotification = false;
}

void ASimulationEntity::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	const bool bResumeWorldNotification = !bSuspendWorldNotification;
	bSuspendWorldNotification = true;
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (bResumeWorldNotification)
	{
		bSuspendWorldNotification = false;
	}
}

void ASimulationEntity::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	bSuspendWorldNotification = true;
	Super::PostEditChangeProperty(PropertyChangedEvent);
	bSuspendWorldNotification = false;
}

void ASimulationEntity::PreEditUndo()
{
	bSuspendWorldNotification = true;
	Super::PreEditUndo();
	bSuspendWorldNotification = false;
}

void ASimulationEntity::PostEditUndo()
{
	bSuspendWorldNotification = true;
	Super::PostEditUndo();
	bSuspendWorldNotification = false;
}

void ASimulationEntity::HandleObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
{
	if (UWorld* World = GetWorld())
	{
		// Need c++ cast as the class has been replaced and Cast<> will return null
		verse::entity* SimulationEntityPtr = static_cast<verse::entity*>(SimulationEntity.Get());

		// We are post re-instantiation, so verse execution is ok!
		const bool bVerseWasBlocked = verse::FExecutionContext::SetBlockExecution(false);
		ON_SCOPE_EXIT { verse::FExecutionContext::SetBlockExecution(bVerseWasBlocked); };

		TSet<TObjectPtr<UObject>> OwnedObjects;

		auto CollectOwnedObjects = [&OwnedObjects](TNotNull<verse::entity*> Entity, auto& CollectOwnedObjectsFunc)->void
		{
			OwnedObjects.Add(Entity);
			FForEachEntityComponentHelper::ForEachComponent(Entity, [&OwnedObjects](verse::component* Comp)
			{
				if (Comp)
				{
					OwnedObjects.Add(Comp);
				}
				return true;
			}, EEntityIterationFlags::SkipValidCheck);

			FForEachEntityHelper::ForEachEntity(Entity, [&OwnedObjects, &CollectOwnedObjectsFunc](verse::entity* OwnedEntity)
			{
				// Everything that is a not root but keep the sub-simulations
				if (OwnedEntity && (!OwnedEntity->IsRootEntity() || OwnedEntity->IsA<verse::simulation_entity>()))
				{
					CollectOwnedObjectsFunc(OwnedEntity, CollectOwnedObjectsFunc);
				}
				return true;
			}, EEntityIterationFlags::SkipValidCheck);
		};
		CollectOwnedObjects(SimulationEntityPtr, CollectOwnedObjects);

		TArray<verse::entity*> EntitiesToTearDown;
		TArray<verse::component*> ComponentsToTearDown;

		for(TMap<UObject*, UObject*>::TConstIterator Itr(OldToNewInstanceMap); Itr; ++Itr)
		{
			UObject* OldObject = Itr.Key();
			UObject* NewObject = Itr.Value();

			const bool bOldObjectOwned = OldObject && (OwnedObjects.Contains(OldObject) || OldObject->IsIn(this));
			UE_LOGF(LogSimulationEntity, Verbose, "HandleObjectReplaced: Old: %ls(0x%p) New: %ls(0x%p) %ls by %ls(0x%p) in World %ls(0x%p)",
				*GetNameSafe(OldObject), OldObject,
				*GetNameSafe(NewObject), NewObject,
				bOldObjectOwned ? TEXT("Owned") : TEXT("NotOwned"),
				*GetName(), this,
				*World->GetName(), World);

			// Only handle objects the simulation entity owns
			if(!bOldObjectOwned)
			{
				continue;
			}

			// Cast are not working as we are in the middle of replacing all classes
			if (OldObject->GetClass()->IsChildOf(SavedEntityClass))
			{
				verse::entity* ReplacedEntity = static_cast<verse::entity*>(OldObject); // Need c++ cast as the class has been replaced and Cast<> will return null
				if (ReplacedEntity->NotificationState != EEntityNotificationState::TearedDown)
				{
					UE_LOGF(LogSimulationEntity, Verbose, "Tearing down Simulation Entity %ls(0x%p), replaced by %ls(0x%p)", *GetNameSafe(OldObject), OldObject, *GetNameSafe(NewObject), NewObject);
					EntitiesToTearDown.Add(ReplacedEntity);
				}
			}
			else if (OldObject->GetClass()->IsChildOf(SavedEntityComponentClass))
			{
				verse::component* ReplacedComp = static_cast<verse::component*>(OldObject); // Need c++ cast as the class has been replaced and Cast<> will return null
				if (ReplacedComp->NotificationState != EEntityNotificationState::TearedDown)
				{
					UE_LOGF(LogSimulationEntity, Verbose, "Tearing down Simulation Entity Component %ls(0x%p), replaced by %ls(0x%p)", *GetNameSafe(OldObject), OldObject, *GetNameSafe(NewObject), NewObject);
					ComponentsToTearDown.Add(ReplacedComp);
				}
			}
		}

		UE::EntityReInstancingHelpers::TearDownReplaced(ComponentsToTearDown, EntitiesToTearDown,
			[World](verse::component* ReplacedComp) { ReplacedComp->TearDownForReInstantiation(World); },
			[World](verse::entity* ReplacedEntity) { ReplacedEntity->TearDownForReInstantiation(World); });
	}
}

void ASimulationEntity::HandleObjectsReInstantiated(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
{
	if (UWorld* World = GetWorld())
	{
		verse::entity* SimulationEntityPtr = Cast<verse::entity>(SimulationEntity.Get());
		if (OldToNewInstanceMap.FindKey(SimulationEntityPtr))
		{
			// We are post re-instantiation, so verse execution is ok!
			const bool bVerseWasBlocked = verse::FExecutionContext::SetBlockExecution(false);
			ON_SCOPE_EXIT { verse::FExecutionContext::SetBlockExecution(bVerseWasBlocked); };

			const EEntityNotificationState NotificationState = World->HasBegunPlay() ? EEntityNotificationState::BeganSimulation : EEntityNotificationState::AddedToScene;
			UE_LOGF(LogSimulationEntity, Verbose, "Rebooting Simulation Entity %ls(0x%p)", *GetNameSafe(SimulationEntityPtr), SimulationEntityPtr);

			SetupSimulationEntity();

			// Handle sub simulations
			for (const auto& ReplacedPair : OldToNewInstanceMap)
			{
				UObject* OldObject = ReplacedPair.Key;
				UObject* NewObject = ReplacedPair.Value;
				if (!OldObject || !NewObject || NewObject->IsTemplate())
				{
					continue;
				}

				if (verse::simulation_entity* NewSimulationEntity = Cast<verse::simulation_entity>(NewObject))
				{
					// Root simulation is already handled
					if (!NewSimulationEntity || NewSimulationEntity == SimulationEntityPtr)
					{
						continue;
					}

					// Find the corresponding parent for this sub simulation in the old to new instances
					// Doing a c style cast as the class has been replace and Cast<> will fail
					verse::entity* OldSimulationEntityPtr = (verse::entity*)(OldObject);

					// Do not use GetParent as the WeakPtr might point to mark as garbage object
					if (verse::entity* OldParent = OldSimulationEntityPtr->Parent.GetEvenIfUnreachable())
					{
						if (UObject*const* NewParent = OldToNewInstanceMap.Find(OldParent))
						{
							verse::entity* NewParentPtr = CastChecked<verse::entity>(*NewParent);
							NewParentPtr->AddEntitiesNative( {NewSimulationEntity} );
						}
						else
						{
							UE_LOGF(LogSimulationEntity, Warning, "Sub-simulation %ls(0x%p) not readded to scene, could not find new parent from the old one %ls(0x%p)", 
								*GetNameSafe(NewSimulationEntity), NewSimulationEntity, *GetNameSafe(OldParent), OldParent);
						}
					}
					else
					{
						UE_LOGF(LogSimulationEntity, Warning, "Sub-simulation %ls(0x%p) not readded to scene, no information about where to readd it (RestoreParent %ls(0x%p)", 
							*GetNameSafe(NewSimulationEntity), NewSimulationEntity, *GetNameSafe(NewSimulationEntity->RestoreParent), NewSimulationEntity->RestoreParent.Get());
					}
				}
			}

			switch (NotificationState)
			{
				case EEntityNotificationState::BeganSimulation:
					SimulationEntityPtr->Initialize(nullptr);
					SimulationEntityPtr->AddedToScene(World);
					SimulationEntityPtr->BeginSimulation();
					break;
				case EEntityNotificationState::AddedToScene:
					SimulationEntityPtr->Initialize(nullptr);
					SimulationEntityPtr->AddedToScene(World);
					break;
				case EEntityNotificationState::Initialized:
					SimulationEntityPtr->Initialize(nullptr);
					break;
				case EEntityNotificationState::Created:
					break;
				default:
					break;
			}
		}

		// Save new classes, needed during re-instantiation as Cast isn't working on old instances because verse compiler replaces them completely.
		SavedEntityClass = verse::entity::StaticClass();
		SavedEntityComponentClass = verse::component::StaticClass();
	}
}

#endif // WITH_EDITOR

ASimulationEntity* ASimulationEntity::GetSimulationEntityActor(TNotNull<const UWorld*> InWorld)
{
	USimulationEntitySubsystem* Subsystem = UWorld::GetSubsystem<USimulationEntitySubsystem>(InWorld);
	return Subsystem ? Subsystem->GetSimulationEntityActor() : nullptr;
}

verse::simulation_entity* ASimulationEntity::GetRootSimulationEntity(TNotNull<const UWorld*> InWorld)
{
	if (const ASimulationEntity* Actor = GetSimulationEntityActor(InWorld))
	{
		return Actor->GetSimulationEntity();
	}

	return nullptr;
}

verse::simulation_entity* ASimulationEntity::GetSimulationEntity(TNotNull<const UWorld*> InWorld, const FVector& InLocation)
{
	if (ASimulationEntity* WorldRootSEA = GetSimulationEntityActor(InWorld))
	{
		if (USimulationLifetimeComponent* LifetimeComponent = WorldRootSEA->GetComponentByClass<USimulationLifetimeComponent>())
		{
			if (verse::simulation_entity* LifetimeSimEntity = LifetimeComponent->GetActiveSimulationEntity(InLocation))
			{
				return LifetimeSimEntity;
			}
		}
	}

	return GetRootSimulationEntity(InWorld);
}

verse::simulation_entity* ASimulationEntity::GetSimulationEntity(TNotNull<const UWorld*> InWorld, const AActor* InActor)
{
	if (ASimulationEntity* WorldRootSEA = GetSimulationEntityActor(InWorld))
	{
		if (USimulationLifetimeComponent* LifetimeComponent = WorldRootSEA->GetComponentByClass<USimulationLifetimeComponent>())
		{
			if (verse::simulation_entity* LifetimeSimEntity = LifetimeComponent->GetActiveSimulationEntity(InActor))
			{
				return LifetimeSimEntity;
			}
		}
	}

	return GetRootSimulationEntity(InWorld);
}

verse::simulation_entity* ASimulationEntity::GetSimulationEntity(verse::entity* InEntity)
{
	return SimulationEntity::GetSimulationEntityImpl<true>(InEntity);
}

verse::simulation_entity* ASimulationEntity::GetSimulationEntity(TNotNull<const UWorld*> InWorld, const ULevel* InLevel)
{
	if (ASimulationEntity* WorldRootSEA = GetSimulationEntityActor(InWorld))
	{
		if (USimulationLifetimeComponent* LifetimeComponent = WorldRootSEA->GetComponentByClass<USimulationLifetimeComponent>())
		{
			if (verse::simulation_entity* LifetimeSimEntity = LifetimeComponent->GetActiveSimulationEntity(InLevel))
			{
				return LifetimeSimEntity;
			}
		}
	}

	return GetRootSimulationEntity(InWorld);
}

verse::simulation_entity* ASimulationEntity::GetOuterSimulationEntity(verse::entity* InEntity)
{
	return SimulationEntity::GetSimulationEntityImpl<false>(InEntity);
}

verse::entity* ASimulationEntity::GetEntityOwner(verse::entity* InEntity)
{
	verse::simulation_entity* SimulationEntity = SimulationEntity::GetSimulationEntityImpl<true>(InEntity);
	return SimulationEntity ? SimulationEntity : InEntity;
}

TOptional<TNonNullPtr<verse::entity>> verse::SceneGraph::operator_U_2eGetSimulationEntity_U(TNonNullPtr<verse::entity> InEntity)
{
	if (verse::entity* SimulationEntityOut = ASimulationEntity::GetSimulationEntity(InEntity))
	{
		return TNonNullPtr(SimulationEntityOut);
	}

	return NullOpt;
}

#undef LOCTEXT_NAMESPACE
