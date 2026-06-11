// Copyright Epic Games, Inc. All Rights Reserved.
#include "MeshPartCollisionElementBuilder.h"

#include "MeshEntityComponent.h"
#include "MeshPart.h"
#include "MeshPartPhysicsAssociation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPartCollisionElementBuilder)

verse::collision_element* UMeshPartCollisionElementBuilder::BuildCollisionElement(verse::component* HitComponent, const Chaos::FPhysicsObjectHandle& PhysicsObject, int32 ElementIndex)
{
	verse::mesh_component* MeshComponent = Cast<verse::mesh_component>(HitComponent);
	if (MeshComponent == nullptr)
	{
		return nullptr;
	}

	// Find the set of all mesh parts for the mesh that we hit which contain the specific object and shape that we hit
	TSet<TNonNullPtr<verse::mesh_part>> MeshParts = verse::FMeshPartPhysicsAssociation::FindMeshPartsForPhysicsObject(MeshComponent, PhysicsObject, ElementIndex);

	TObjectPtr<verse::mesh_part_collision_element> CollisionElement = NewObject<verse::mesh_part_collision_element>();
	CollisionElement->MeshParts.Init(MeshParts.Array(), CollisionElement);
	return CollisionElement;
}
