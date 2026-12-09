// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsComponentBridge.h"
#include "ActorEntitySubsystem.h"
#include "Components/PrimitiveComponent.h"
#include "Entity.h"
#include "PhysicsEntityComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PhysicsComponentBridge)

void FPhysicsComponentBridge::Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
{
	FActorEntityBridge::Initialize(InObject, InEntity);

	PrimitiveComponent = Cast<UPrimitiveComponent>(InObject);
	PhysicsComponent = InEntity->GetComponentByType<verse::physics_component>();

	if (!PhysicsComponent.IsValid())
	{
		PhysicsComponent = NewObject<verse::physics_component>(InEntity, NAME_None, RF_Transactional);
		PhysicsComponent->SetWantsImplementation(false);

		InEntity->AddComponents(TArray<TNonNullPtr<verse::component>>({PhysicsComponent.Get()}));
	}
}

void FPhysicsComponentBridge::Bind()
{
	FActorEntityBridge::Bind();

	if (ensure(PrimitiveComponent.IsValid() && PhysicsComponent.IsValid()))
	{
		UObjectHelper = NewObject<UPhysicsComponentBridgeHelper>();
		UObjectHelper->OnActorComponentHit.BindSP(this, &FPhysicsComponentBridge::HandleActorComponentHit);
		PrimitiveComponent->OnComponentHit.AddDynamic(UObjectHelper.Get(), &UPhysicsComponentBridgeHelper::HandleActorComponentHit);
	}
}

void FPhysicsComponentBridge::UnBind()
{
	FActorEntityBridge::UnBind();

	if (PrimitiveComponent.IsValid())
	{
		PrimitiveComponent->OnComponentHit.RemoveAll(UObjectHelper);
	}

	UObjectHelper = nullptr;
}

void FPhysicsComponentBridge::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(UObjectHelper);
}

void FPhysicsComponentBridge::HandleActorComponentHit(UPrimitiveComponent* InPrimitiveComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit)
{
	if (PhysicsComponent.IsValid())
	{
		verse::hit_result HitResult;
		HitResult.ThisEntity = PhysicsComponent->GetEntity();
		HitResult.ThisComponent = PhysicsComponent.Get();

		UActorEntitySubsystem* InteropSubsystem = UActorEntitySubsystem::Get(InPrimitiveComponent);
		verse::entity* OtherEntity = InteropSubsystem ? InteropSubsystem->FindEntityForComponent(OtherComponent) : nullptr;
		if (OtherEntity)
		{
			HitResult.OtherEntity = OtherEntity;
			HitResult.OtherComponent = OtherEntity->GetComponentByType<verse::physics_component>();
		}

		HitResult.HitLocation = VerseSpatialMath::FromFVector(Hit.Location);
		HitResult.HitNormal = VerseSpatialMath::FromFVector(Hit.Normal);

		PhysicsComponent->DispatchPhysicsCollisionHit(HitResult);
	}
}

void UPhysicsComponentBridgeHelper::HandleActorComponentHit(UPrimitiveComponent* PrimitiveComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit)
{
	OnActorComponentHit.ExecuteIfBound(PrimitiveComponent, OtherActor, OtherComponent, NormalImpulse, Hit);
}
