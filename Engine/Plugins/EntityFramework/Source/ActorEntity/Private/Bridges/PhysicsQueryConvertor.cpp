// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Bridges/PhysicsQueryConvertor.h"
#include "ActorEntitySubsystem.h"
#include "Component.h"
#include "Engine/ActorInstanceHandle.h"
#include "Entity.h"
#include "MeshEntityComponent.h"
#include "TransformEntityComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PhysicsQueryConvertor)

verse::entity* UPhysicsQueryConvertor::GetEntityForActor(const FActorInstanceHandle& ActorHandle, USceneComponent* ActorComponent)
{
	if (IsValid(ActorEntitySubsystem))
	{
		if (verse::entity* ComponentEntity = ActorEntitySubsystem->FindEntityForComponent(ActorComponent))
		{
			return ComponentEntity;
		}

		// For now, assume no Instanced/Lightweight Actors are fronted by entities
		// so do not call ActorHandle.GetActor() which would cause an InstancedActor to be instantiated
		// TODO: UActorEntitySubsystem::FindEntityForActor should take an FActorHandle rather than AActor*
		if (AActor* Actor = ActorHandle.GetCachedActor())
		{
			if (verse::entity* ActorEntity = ActorEntitySubsystem->FindEntityForActor(Actor))
			{
				return ActorEntity;
			}
		}
	}
	return nullptr;
}

verse::component* UPhysicsQueryConvertor::GetEntityComponent(const FActorInstanceHandle& ActorHandle, USceneComponent* ActorComponent)
{
	// TODO: revisit this when rigid_body_components aggregate collision
	if (verse::entity* ActorEntity = GetEntityForActor(ActorHandle, ActorComponent))
	{
		// Actors should produce the mesh_component as the hit component
		if (verse::component* MeshComponent = ActorEntity->GetComponentByType<verse::mesh_component>())
		{
			return MeshComponent;
		}

		// But if we don't have a mesh, return the transform_component
		// (This is so that we can at least extract the hit entity for entity enter/exit events, even if we
		// can't generate full overlap or hit events)
		if (verse::component* TransformComponent = ActorEntity->GetComponentByType<verse::transform_component>())
		{
			return TransformComponent;
		}
	}

	return nullptr;
}
