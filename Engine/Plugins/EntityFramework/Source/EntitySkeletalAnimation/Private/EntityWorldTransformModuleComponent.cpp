// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityWorldTransformModuleComponent.h"

#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFMeshTransformComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityWorldTransformModuleComponent)

void FEntityWorldTransformModuleComponent::SetMeshComponent(verse::mesh_component* InMeshComponent)
{
	OwnerComponent = InMeshComponent;
}

void FEntityWorldTransformModuleComponent::OnBeginExecution(float InDeltaTime)
{
	verse::mesh_component* Owner = OwnerComponent.Get();
	const IPrimitiveComponent* Prim = Owner ? Owner->GetImplementationAs<FMeshEntityComponentImpl>() : nullptr;
	if (Prim == nullptr)
	{
		return;
	}

	// The module iterates its components while this runs, so adding one here is not safe. CreateSystem adds it up front.
	if (FUAFMeshTransformComponent* MeshTransformComponent = GetModuleInstance().TryGetComponent<FUAFMeshTransformComponent>())
	{
		MeshTransformComponent->SetMeshTransform(Prim->GetTransform());
	}
}
