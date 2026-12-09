// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorEntityBridge.h"
#include "Math/MathFwd.h"
#include "PhysicsEntityComponent.h"
#include "UObject/GCObject.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "PhysicsComponentBridge.generated.h"

namespace verse
{
	class entity;
}

class AActor;
class UPhysicsComponentBridgeHelper;
class UPrimitiveComponent;
struct FHitResult;

class FPhysicsComponentBridge : public TActorEntityBridge<verse::physics_component>, public FGCObject
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override
	{
		return TEXT("FPhysicsComponentBridge");
	}

private:
	void HandleActorComponentHit(UPrimitiveComponent* InPrimitiveComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit);

	TWeakObjectPtr<UPrimitiveComponent> PrimitiveComponent;
	TWeakObjectPtr<verse::physics_component> PhysicsComponent;

	TObjectPtr<UPhysicsComponentBridgeHelper> UObjectHelper;
};

UCLASS()
class UPhysicsComponentBridgeHelper : public UObject
{
	GENERATED_BODY()

private:

	UFUNCTION()
	void HandleActorComponentHit(UPrimitiveComponent* PrimitiveComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit);

	DECLARE_DELEGATE_FiveParams(FOnActorComponentHit, UPrimitiveComponent*, AActor*, UPrimitiveComponent*, FVector, const FHitResult&)
	FOnActorComponentHit OnActorComponentHit;

	friend FPhysicsComponentBridge;
};
