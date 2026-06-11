// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActorEntitySubsystem.h"
#include "ActorEntityComponent.h"
#include "Bridges/LandscapeComponentBridge.h"
#include "Bridges/ParticleSystemComponentBridge.h"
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
#include "SimulationEntity.h"
#include "LandscapeHeightfieldCollisionComponent.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(ActorEntitySubsystem)

DECLARE_LOG_CATEGORY_EXTERN(LogActorEntitySubsystem, Log, All);
DEFINE_LOG_CATEGORY(LogActorEntitySubsystem);

UActorEntitySubsystem* UActorEntitySubsystem::Get(const UObject* WorldContextObject)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UActorEntitySubsystem>() : nullptr;
}

void UActorEntitySubsystem::PostInitialize()
{
	Super::PostInitialize();

	RegisterEntityBridgeForObject<FParticleSystemComponentBridge>(UFXSystemComponent::StaticClass());
	//RegisterEntityBridgeForObject<FPhysicsComponentBridge>(UPrimitiveComponent::StaticClass()); // UE-214406, Enable once again when the physics_component has a purpose again
	RegisterEntityBridgeForObject<FSoundComponentBridge>(UAudioComponent::StaticClass());
	RegisterEntityBridgeForObject<FStaticMeshComponentBridge>(UStaticMeshComponent::StaticClass());
	RegisterEntityBridgeForObject<FTransformComponentBridge>(AActor::StaticClass());
	//RegisterEntityBridgeForObject<FTransformComponentBridge>(USceneComponent::StaticClass());
	RegisterEntityBridgeForObject<FTagComponentBridge>(AActor::StaticClass());
	RegisterEntityBridgeForObject<FPossessableComponentBridge>(APawn::StaticClass(), /*bRegisterOnClients=*/false);
	RegisterEntityBridgeForObject<FLandscapeComponentBridge>(ULandscapeHeightfieldCollisionComponent::StaticClass());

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

