// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityWorldTransformModuleComponent.h"

#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFMeshTransformComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityWorldTransformModuleComponent)

void FEntityWorldTransformModuleComponent::SetMeshImpl(FMeshEntityComponentImpl_Skinned* InMeshImpl)
{
	OwnerComponent = InMeshImpl ? InMeshImpl->GetMeshComponent() : nullptr;
}

void FEntityWorldTransformModuleComponent::OnBeginExecution(float InDeltaTime)
{
	verse::mesh_component* Owner = OwnerComponent.Get();
	const IPrimitiveComponent* Prim = Owner ? Owner->GetImplementationAs<FMeshEntityComponentImpl>() : nullptr;
	if (Prim)
	{
		GetModuleInstance().GetOrAddComponent<FUAFMeshTransformComponent>().SetMeshTransform(Prim->GetTransform());
	}
}
