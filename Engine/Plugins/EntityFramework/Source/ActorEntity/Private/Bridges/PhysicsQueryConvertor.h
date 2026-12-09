// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Collision/CollisionQuery.h"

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
