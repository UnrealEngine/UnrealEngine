// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityWorldTransformModuleComponent.h"

#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityWorldTransformModuleComponent)

void FEntityWorldTransformModuleComponent::SetMeshComponent(verse::mesh_component* InMeshComponent)
{
	OwnerComponent = InMeshComponent;
	PushTransforms();
}

void FEntityWorldTransformModuleComponent::OnBeginExecution(float InDeltaTime)
{
	PushTransforms();
}

void FEntityWorldTransformModuleComponent::PushTransforms()
{
	verse::mesh_component* Owner = OwnerComponent.Get();
	const IPrimitiveComponent* Prim = Owner ? Owner->GetImplementationAs<FMeshEntityComponentImpl>() : nullptr;
	if (Prim == nullptr)
	{
		return;
	}

	// A mesh_component has no transform of its own, so the entity's transform is both the mesh and the host transform
	const FTransform EntityTransform = Prim->GetTransform();
	PushMeshTransform(EntityTransform);
	PushHostTransform(EntityTransform);
}
