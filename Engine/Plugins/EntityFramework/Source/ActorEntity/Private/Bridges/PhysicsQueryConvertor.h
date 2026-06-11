// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysicsCore/Collision/CollisionQuery.h"

#include "PhysicsQueryConvertor.generated.h"

class UActorEntitySubsystem;

namespace verse
{
	class component;
	class entity;
}

// Used by the scene query system to convert hits against Actors and ActorComponents
// into hits against Entities and EntityComponents. See physics_scene_component.
UCLASS()
class UPhysicsQueryConvertor : public UObject, public ICollisionQueryActorConvertor
{
	GENERATED_BODY()

public:

	void SetActorEntitySubsystem(UActorEntitySubsystem* InSubsystem)
	{
		ActorEntitySubsystem = InSubsystem;
	}

	ACTORENTITY_API virtual verse::component* GetEntityComponent(const FActorInstanceHandle& ActorHandle, USceneComponent* ActorComponent) override final;

private:
	ACTORENTITY_API verse::entity * GetEntityForActor(const FActorInstanceHandle& ActorHandle, USceneComponent* ActorComponent);

	UPROPERTY()
	TObjectPtr<UActorEntitySubsystem> ActorEntitySubsystem;
};
