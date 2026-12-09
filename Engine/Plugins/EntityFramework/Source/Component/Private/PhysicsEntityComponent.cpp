// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "PhysicsEntityComponent.h"

#include "Chaos/PhysicsObjectInterface.h"
#include "Entity.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "MeshEntityComponent.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "TransformEntityComponent.h"
#include "VerseEvent.h"
#include "SceneGraph.hit_result.gen.ipp"
#include "SceneGraph.physics_component.gen.ipp"

#if WITH_EDITOR
#include "Entity.h"
#include "Misc/UObjectToken.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PhysicsEntityComponent)

#define LOCTEXT_NAMESPACE "physics_component"

namespace verse {

PHYSICS_COMPONENT_IMPL()

physics_component::physics_component()
: InternalChaosData(this)
{
	ImplementationClass = UPhysicsEntityComponent_Implementation::StaticClass();
}

void physics_component::OnInitializedInternal()
{
#if WITH_EDITOR
	// Temp message for component while it has no real purpose, UE-214406
	FMessageLog("UEFNValidation").Warning()
		->AddToken(FURLToken::Create(FString::Printf(TEXT("https://jira.it.epicgames.com/browse/UE-214406")), LOCTEXT("Entity_DoNotUseComponent_Part1", "UE-214406")))
		->AddToken(FTextToken::Create(LOCTEXT("Entity_DoNotUseComponent_Part2", "The physics component (")))
		->AddToken(FUObjectToken::Create(this))
		->AddToken(FTextToken::Create(LOCTEXT("Entity_DoNotUseComponent_Part3", ") on Entity (")))
		->AddToken(FUObjectToken::Create(Entity))
		->AddToken(FTextToken::Create(LOCTEXT("Entity_DoNotUseComponent_Part4", ") has no purpose at the moment, please remove this component and use the collision component instead")));
#endif

	Super::OnInitializedInternal();

	TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
	checkf(TransformComponent, TEXT("This physics component is expecting a transform component"));

	MeshComponent = Entity->GetComponentByType<mesh_component>();

	if (ImplementationClass && bWantsImplementation.Get())
	{
		Impl = NewObject<UPhysicsEntityComponent_Implementation>(this, ImplementationClass.Get());
		Impl->AddToCluster(this);
		Impl->Initialize();
	}
}

void physics_component::OnUninitializingInternal()
{
	TransformComponent = nullptr;
	MeshComponent = nullptr;

	if (Impl)
	{
		Impl->Uninitialize();
	}

	component::OnUninitializingInternal();
}

void physics_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();

	if (Enabled.Get() && Impl)
	{
		Impl->AddToWorld();
	}
}

void physics_component::OnRemovingFromSceneInternal()
{
	if (Impl)
	{
		Impl->RemoveFromWorld();
	}

	component::OnRemovingFromSceneInternal();
}

void physics_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	physics_component* PhysicsComponent = (physics_component*)InThis;
	check(PhysicsComponent);

	Collector.AddReferencedObject(PhysicsComponent->TransformComponent, PhysicsComponent);
	Collector.AddReferencedObject(PhysicsComponent->MeshComponent, PhysicsComponent);
	Collector.AddReferencedObject(PhysicsComponent->Impl, PhysicsComponent);
}

void physics_component::DispatchPhysicsCollisionHit(const hit_result& HitResult)
{
	if (event* Event = Cast<event>(HitEvent.Get().GetObject().Get()))
	{
		Event->Signal(FVerseValue(HitResult));
	}
}

void physics_component::SetWantsImplementation(bool bWants)
{
	bWantsImplementation = bWants;
}

ECollisionEnabled::Type physics_component::GetCollisionEnabled() const
{
	if (Enabled.Get() && Impl)
	{
		return Impl->GetCollisionEnabled();
	}

	return ECollisionEnabled::NoCollision;
}

const FCollisionResponseContainer& physics_component::GetCollisionResponseToChannels() const
{
	if (Impl)
	{
		return Impl->GetCollisionResponseToChannels();
	}

	return FCollisionResponseContainer::GetDefaultResponseContainer();
}

void physics_component::Enable()
{
	Enabled = true;
	UpdateImplState();
}

void physics_component::Disable()
{
	Enabled = false;
	UpdateImplState();
}

TOptional<EVerseTrue> physics_component::IsEnabled()
{
	return (Enabled.Get() && IsInScene()) ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

void physics_component::OnRep_Enabled()
{
	UpdateImplState();
	OnEnabledChanged().Broadcast(*this);
}

void physics_component::UpdateImplState()
{
	if (Impl)
	{
		if (Enabled.Get() && IsInScene())
		{
			Impl->AddToWorld();
		}
		else
		{
			Impl->RemoveFromWorld();
		}
	}
}
	
} // verse

void UPhysicsEntityComponent_Implementation::Initialize()
{
}

void UPhysicsEntityComponent_Implementation::Uninitialize()
{
}

void UPhysicsEntityComponent_Implementation::AddToWorld()
{
	InitBodyInstance();

	// The body instance receives the finalized entity transform before the physics simulation consumes it.
	// UpdateImplState can call AddToWorld again while the connector is still registered.
	verse::physics_component* PhysicsComponent = GetPhysicsComponent();
	if (PhysicsComponent && PhysicsComponent->TransformComponent && !UpdateBodyInstanceTransformConnector.IsConnected())
	{
		FUpdateDependencies Deps;
		Deps.SignaledBy.Add(PhysicsComponent->TransformComponent->GetTransformChangedConnector());
		UpdateBodyInstanceTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(GetWorld()).RegisterObject(this, &UPhysicsEntityComponent_Implementation::UpdateBodyInstanceTransform, Deps);
	}
}

void UPhysicsEntityComponent_Implementation::RemoveFromWorld()
{
	if (UpdateBodyInstanceTransformConnector.IsConnected())
	{
		FExecutionManager::Get().Unregister(UpdateBodyInstanceTransformConnector);
	}

	TermBodyInstance();
}

ECollisionEnabled::Type UPhysicsEntityComponent_Implementation::GetCollisionEnabled() const
{
	return BodyInstance.GetCollisionEnabled();
}

const FCollisionResponseContainer& UPhysicsEntityComponent_Implementation::GetCollisionResponseToChannels() const
{
	return BodyInstance.GetResponseToChannels();
}

verse::physics_component* UPhysicsEntityComponent_Implementation::GetPhysicsComponent() const
{
	return GetTypedOuter<verse::physics_component>();
}

FTransform UPhysicsEntityComponent_Implementation::GetTransform() const
{
	verse::physics_component* PhysicsComponent = GetPhysicsComponent();
	return (PhysicsComponent && PhysicsComponent->TransformComponent) ? PhysicsComponent->TransformComponent->GetGlobalFTransform() : FTransform();
}

TNotNull<UWorld*> UPhysicsEntityComponent_Implementation::GetWorldChecked() const
{
	UWorld* World = GetWorld();
	check(World);
	return World;
}

void UPhysicsEntityComponent_Implementation::InitBodyInstance()
{
	verse::physics_component* PhysicsComponent = GetPhysicsComponent();

	if (PhysicsComponent && PhysicsComponent->MeshComponent)
	{
		if (UBodySetup* BodySetup = PhysicsComponent->MeshComponent.Get()->GetBodySetup())
		{
			// Create new BodyInstance at given location.
			FTransform BodyTransform = GetTransform();

			// Here we make sure we don't have zero scale. This still results in a body being made and placed in
			// world (very small) but is consistent with a body scaled to zero.
			const FVector BodyScale = BodyTransform.GetScale3D();
			if (BodyScale.IsNearlyZero())
			{
				BodyTransform.SetScale3D(FVector(UE_KINDA_SMALL_NUMBER));
			}
	#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			if ((BodyInstance.GetCollisionEnabled() != ECollisionEnabled::NoCollision) && (FMath::IsNearlyZero(BodyScale.X) || FMath::IsNearlyZero(BodyScale.Y) || FMath::IsNearlyZero(BodyScale.Z)))
			{
				UE_LOGF(LogPhysics, Warning, "Scale for %ls has a component set to zero, which will result in a bad body instance. Scale:%ls", *GetPathNameSafe(this), *BodyScale.ToString());

				// User warning has been output - fix up the scale to be valid for physics
				BodyTransform.SetScale3D(FVector(
					FMath::IsNearlyZero(BodyScale.X) ? UE_KINDA_SMALL_NUMBER : BodyScale.X,
					FMath::IsNearlyZero(BodyScale.Y) ? UE_KINDA_SMALL_NUMBER : BodyScale.Y,
					FMath::IsNearlyZero(BodyScale.Z) ? UE_KINDA_SMALL_NUMBER : BodyScale.Z
				));
			}
	#endif

			// Block all by default until we have more customizable control
			BodyInstance.SetResponseToAllChannels(ECR_Block);

			// Create the body.
			// @Todo figure out if we want to expose similar concept as mobility
			const FInitBodySpawnParams SpawnParams( /*bStaticPhysics*/false, /*bPhysicsTypeDeterminesSimulation*/true);
			BodyInstance.InitBody(BodySetup, BodyTransform, 
				nullptr, // PrimitiveComponent 
				PhysicsComponent, // SourceObject
				GetWorldChecked()->GetPhysicsScene(), SpawnParams);
			
			if (Chaos::FSingleParticlePhysicsProxy* ProxyHandle = BodyInstance.GetPhysicsActor())
			{
				TArray<Chaos::FPhysicsObjectHandle> PhysicsObjects{ ProxyHandle->GetPhysicsObject()};
				FLockedWritePhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockWrite(PhysicsObjects);
				Interface->SetUserDefinedEntity(PhysicsObjects, &(PhysicsComponent->InternalChaosData));
			}

			//if (PhysicsComponent->VisibilityChannelResponseOverride->IsSet())
			//{
			//	BodyInstance.SetResponseToChannel(ECC_Visibility, (ECollisionResponse)PhysicsComponent->VisibilityChannelResponseOverride->GetValue());
			//}

			// Add interaction trace collision
			BodyInstance.SetResponseToChannel(ECC_GameTraceChannel1 /*FCC_Trace_Interaction*/, ECR_Block);
		}
	}
}

void UPhysicsEntityComponent_Implementation::TermBodyInstance()
{
	if (BodyInstance.IsValidBodyInstance())
	{
		if (Chaos::FSingleParticlePhysicsProxy* ProxyHandle = BodyInstance.GetPhysicsActor())
		{
			TArray<Chaos::FPhysicsObjectHandle> PhysicsObjects{ ProxyHandle->GetPhysicsObject() };
			FLockedWritePhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockWrite(PhysicsObjects);
			Interface->SetUserDefinedEntity(PhysicsObjects, nullptr);
		}

		// We tell the BodyInstance to shut down the physics-engine data.
		BodyInstance.TermBody();
	}
}

void UPhysicsEntityComponent_Implementation::UpdateBodyInstanceTransform(float DeltaTime)
{
	if (BodyInstance.IsValidBodyInstance())
	{
		BodyInstance.SetBodyTransform(GetTransform(), ETeleportType::ResetPhysics);
	}
}

#undef LOCTEXT_NAMESPACE
