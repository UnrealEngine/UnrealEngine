// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigidPhysicsCore/Collision/CollisionQuery.h"
#include "UObject/Object.h"

#include "MeshPartCollisionElementBuilder.generated.h"

// Default ICollisionElementBuilder for verse scene queries: when a mesh_component is hit, returns
// a mesh_part_collision_element listing the mesh_parts that contain the hit physics object/shape.
// Owned and installed by physics_scene_component, so it works regardless of whether the
// actor<->entity bridge (UActorEntitySubsystem) is active.
UCLASS()
class UMeshPartCollisionElementBuilder : public UObject, public ICollisionElementBuilder
{
	GENERATED_BODY()

public:
	COMPONENT_API virtual verse::collision_element* BuildCollisionElement(verse::component* HitComponent, const Chaos::FPhysicsObjectHandle& PhysicsObject, int32 ElementIndex) override final;
};
