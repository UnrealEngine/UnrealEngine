// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActorEntitySubsystem.h"
#include "ActorEntityComponent.h"
#include "Bridges/LandscapeComponentBridge.h"
#include "Bridges/ParticleSystemComponentBridge.h"
#include "Bridges/PawnMovementBridge.h"
#include "Bridges/PhysicsComponentBridge.h"
#include "Bridges/PhysicsQueryConvertor.h"
#include "Bridges/PossessableComponentBridge.h"
#include "Bridges/SoundComponentBridge.h"
#include "Bridges/StaticMeshComponentBridge.h"
#include "Bridges/TagComponentBridge.h"
#include "Bridges/TransformComponentBridge.h"
#include "Components/AudioComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FXSystemComponent.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "LevelEntity.h"
#include "PhysicsSceneComponent.h"
#include "PossessableComponent.h"
#include "SimulationEntity.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "SceneGraph.transform_bridge_origin.gen.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActorEntitySubsystem)

DECLARE_LOG_CATEGORY_EXTERN(LogActorEntitySubsystem, Log, All);
DEFINE_LOG_CATEGORY(LogActorEntitySubsystem);

UActorEntitySubsystem* UActorEntitySubsystem::Get(const UObject* WorldContextObject)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UActorEntitySubsystem>() : nullptr;
}

TSubclassOf<verse::possessable_component> UActorEntitySubsystem::GetDefaultPossessableComponentClass() const
{
	return verse::possessable_component::StaticClass();
}

void UActorEntitySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.AddUObject(this, &UActorEntitySubsystem::OnCompiledInUObjectsRemoved);
}

void UActorEntitySubsystem::Deinitialize()
{
	FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.RemoveAll(this);
	BridgeMappingInfo.Empty();

	Super::Deinitialize();
}

void UActorEntitySubsystem::PostInitialize()
{
	Super::PostInitialize();

	RegisterEntityBridgeForObject<FParticleSystemComponentBridge>(this, UFXSystemComponent::StaticClass());
	//RegisterEntityBridgeForObject<FPhysicsComponentBridge>(this, UPrimitiveComponent::StaticClass()); // UE-214406, Enable once again when the physics_component has a purpose again
	RegisterEntityBridgeForObject<FSoundComponentBridge>(this, UAudioComponent::StaticClass());
	RegisterEntityBridgeForObject<FStaticMeshComponentBridge>(this, UStaticMeshComponent::StaticClass());
	RegisterEntityBridgeForObject<FTransformComponentBridge>(this, AActor::StaticClass());
	//RegisterEntityBridgeForObject<FTransformComponentBridge>(this, USceneComponent::StaticClass());
	RegisterEntityBridgeForObject<FPawnMovementBridge>(this, APawn::StaticClass());
	RegisterEntityBridgeForObject<FTagComponentBridge>(this, AActor::StaticClass());
	RegisterEntityBridgeForObject<FPossessableComponentBridge>(this, APawn::StaticClass(), /*bRegisterOnClients=*/false);
	RegisterEntityBridgeForObject<FLandscapeComponentBridge>(this, ULandscapeHeightfieldCollisionComponent::StaticClass());

	SetupPhysicsQueryConvertor();
}


void UActorEntitySubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// TODO: Move this to it's own subsystem and make it so that entities aren't reliant on actors.
	// Make sure the persistent SimEntity and LevelEntity exist at this point.
	ALevelEntity::GetOrCreateLevelEntityActor(InWorld.PersistentLevel);
	if (verse::simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(&InWorld))
	{
		ConfigureSimulationEntityForPhysics(RootSim);
	}
}
verse::entity* UActorEntitySubsystem::FindEntityForActor(AActor* Actor, const bool bAllowCreateEntity)
{
	const UActorEntityComponent* InteropComponent = Actor ? Actor->GetComponentByClass<UActorEntityComponent>() : nullptr;

	return InteropComponent ? InteropComponent->GetRootEntity() : nullptr;
}

verse::entity* UActorEntitySubsystem::FindEntityForComponent(const USceneComponent* SceneComponent)
{
	const AActor* Actor = SceneComponent ? SceneComponent->GetOwner() : nullptr;
	const UActorEntityComponent* InteropComponent = Actor ? Actor->GetComponentByClass<UActorEntityComponent>() : nullptr;

	return InteropComponent ? InteropComponent->GetEntityForComponent(SceneComponent) : nullptr;
}

AActor* UActorEntitySubsystem::FindActorForEntity(const verse::entity* Entity) const
{
	AActor* Actor = nullptr;
	USceneComponent* SceneComponent = nullptr;
	FindActorAndComponentForEntity(Entity, Actor, SceneComponent);
	return Actor;
}

void UActorEntitySubsystem::FindActorAndComponentForEntity(const verse::entity* Entity, AActor*& OutActor, USceneComponent*& OutComponent) const
{
	OutActor = nullptr;
	OutComponent = nullptr;
	
	if (!Entity)
	{
		return;
	}

	const TWeakObjectPtr<UActorEntityComponent>* InteropComponentPtr = ActorEntityToComponentMap.Find(Entity);
	if (!InteropComponentPtr)
	{
		// Maybe this is a child entity corresponding with a component. Look for an owning entity which maps the actor.
		if (verse::entity* ParentEntity = Entity->GetParentNative())
		{
			InteropComponentPtr = ActorEntityToComponentMap.Find(ParentEntity);
		}
	}

	const UActorEntityComponent* InteropComponent = InteropComponentPtr ? InteropComponentPtr->Get() : nullptr;
	if (InteropComponent)
	{
		OutActor = InteropComponent->GetOwner();
		OutComponent = InteropComponent->GetComponentForEntity(Entity);
	}
}

const FActorEntityInteropRules* UActorEntitySubsystem::FindInteropRulesForActor(TNotNull<const AActor*> Actor) const
{
	const UClass* ActorClass = Actor->GetClass();
	const UClass* ClosestClass = nullptr;
	const FActorEntityInteropRules* ClosestRule = nullptr;

	for (const FActorEntityInteropRules& ActorEntityRule : GetActorEntityInteropRules())
	{
		const UClass* RuleClass = ActorEntityRule.ActorClass.Get();
		if (RuleClass && ActorClass->IsChildOf(RuleClass))
		{
			if (!ClosestClass || RuleClass->IsChildOf(ClosestClass))
			{
				ClosestClass = RuleClass;
				ClosestRule = &ActorEntityRule;
			}
		}
	}

	if (ClosestRule != nullptr)
	{
		UE_LOGF(LogActorEntitySubsystem, Verbose, "Evaluated FindInteropRulesForActor %ls of class %ls -- ClosestRuleClass = %ls", 
			*Actor->GetActorNameOrLabel(), *ActorClass->GetName(), *ClosestClass->GetName());
	}
	else
	{
		UE_LOGF(LogActorEntitySubsystem, Verbose, "Evaluated FindInteropRulesForActor %ls of class %ls -- No rule found",
			*Actor->GetActorNameOrLabel(), *ActorClass->GetName());
	}

	return ClosestRule;
}

void UActorEntitySubsystem::RegisterActorEntity(verse::entity* Entity, UActorEntityComponent* ActorEntityComponent)
{
	ActorEntityToComponentMap.Add(Entity, ActorEntityComponent);
}

void UActorEntitySubsystem::UnregisterActorEntity(verse::entity* Entity)
{
	ActorEntityToComponentMap.Remove(Entity);
}

void UActorEntitySubsystem::RemoveBridgeMappingsForOwner(const TWeakObjectPtr<const UObject>& Owner)
{
	const int32 NumRemoved = BridgeMappingInfo.RemoveAll([&Owner](const FBridgeMappingInfo& Info) { return Info.Owner.HasSameIndexAndSerialNumber(Owner); });
	if (NumRemoved == 0)
	{
		return;
	}

	TSet<UActorEntityComponent*> ActorEntityComponents;
	for (const TPair<TWeakObjectPtr<verse::entity>, TWeakObjectPtr<UActorEntityComponent>>& EntityAndComponent : ActorEntityToComponentMap)
	{
		if (UActorEntityComponent* ActorEntityComponent = EntityAndComponent.Value.Get())
		{
			ActorEntityComponents.Add(ActorEntityComponent);
		}
	}
	for (UActorEntityComponent* ActorEntityComponent : ActorEntityComponents)
	{
		ActorEntityComponent->RemoveBridgesForOwner(Owner);
	}
}

void UActorEntitySubsystem::UnregisterEntityBridgesForOwner(TNotNull<const UObject*> Owner)
{
	const UObject* OwnerPtr = Owner;
	RemoveBridgeMappingsForOwner(TWeakObjectPtr<const UObject>(OwnerPtr));
}

void UActorEntitySubsystem::OnCompiledInUObjectsRemoved(TConstArrayView<UPackage*> Packages)
{
	TArray<TWeakObjectPtr<const UObject>> Owners;
	for (const FBridgeMappingInfo& Info : BridgeMappingInfo)
	{
		const UClass* OwnerNativeClass = Info.OwnerNativeClass.Get();
		if (OwnerNativeClass && Packages.Contains(OwnerNativeClass->GetOuterUPackage())
			&& !Owners.ContainsByPredicate([&Info](const TWeakObjectPtr<const UObject>& Owner) { return Owner.HasSameIndexAndSerialNumber(Info.Owner); }))
		{
			Owners.Add(Info.Owner);
		}
	}

	for (const TWeakObjectPtr<const UObject>& Owner : Owners)
	{
		RemoveBridgeMappingsForOwner(Owner);
	}
	UE_CLOGF(!Owners.IsEmpty(), LogActorEntitySubsystem, Log, "Removed entity bridge registrations of %d owner(s) whose native package is being unloaded", Owners.Num());
}

void UActorEntitySubsystem::ConfigureSimulationEntityForPhysics(verse::simulation_entity* SimEntity) const
{
	if (ensure(PhysicsQueryConvertor && SimEntity))
	{
		if (verse::physics_scene_component* PhysicsSceneComponent = verse::physics_scene_component::GetForEntity(SimEntity))
		{
			PhysicsSceneComponent->SetQueryConvertor(PhysicsQueryConvertor);
		}
	}
}

Etransform_bridge_origin UActorEntitySubsystem::GetDefaultTransformOrigin(TNotNull<const AActor*> Actor) const
{
	return Etransform_bridge_origin::Center;
}

void UActorEntitySubsystem::OnActorSpawned(AActor* Actor)
{
	if (Actor)
	{
		if (const FActorEntityInteropRules* InteropRules = FindInteropRulesForActor(Actor))
		{
			if (InteropRules->ActorEntityConsidered > EConsideredForActorEntityInterop::No)
			{
				InitInteropForActor(Actor, nullptr, InteropRules->bEnableEntityReplication);
			}
		}
	}
}

void UActorEntitySubsystem::SetupPhysicsQueryConvertor()
{
	if (!IsValid(PhysicsQueryConvertor))
	{
		PhysicsQueryConvertor = NewObject<UPhysicsQueryConvertor>(this);
		PhysicsQueryConvertor->SetActorEntitySubsystem(this);
	}
}

UActorEntityComponent* UActorEntitySubsystem::InitInteropForActor(TNotNull<AActor*> Actor, verse::entity* RootEntity, bool bReplicated, bool bAddToSimulation)
{
	UActorEntityComponent* InteropComponent = Actor->FindComponentByClass<UActorEntityComponent>();
	if (ensure(!InteropComponent))
	{
		InteropComponent = NewObject<UActorEntityComponent>(Actor);
		if (RootEntity)
		{
			InteropComponent->SetRootEntity(RootEntity);
		}
		if (Actor->GetWorld() && Actor->GetWorld()->GetNetMode() != NM_Client)
		{
			InteropComponent->SetIsReplicated(bReplicated);
		}
		Actor->AddInstanceComponent(InteropComponent);
		InteropComponent->RegisterComponent();
		if (bAddToSimulation)
		{
			const FActorEntityInteropRules* InteropRules = FindInteropRulesForActor(Actor);
			const bool bDisableTransformReplication = InteropRules ? (InteropRules->bEnableEntityReplication && InteropRules->bDisableRootEntityTransformReplication) : true;
			InteropComponent->AddEntityToSimulation(bDisableTransformReplication);
		}
	}
	return InteropComponent;
}

const TArray<FActorEntityInteropRules>& UActorEntitySubsystem::GetActorEntityInteropRules() const
{
	static TArray<FActorEntityInteropRules> StaticArray;
	return StaticArray;
}

