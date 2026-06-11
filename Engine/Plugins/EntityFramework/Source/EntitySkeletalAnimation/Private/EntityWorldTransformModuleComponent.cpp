// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityWorldTransformModuleComponent.h"

#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFMeshTransformComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityWorldTransformModuleComponent)

void FEntityWorldTransformModuleComponent::SetMeshImpl(UMeshEntityComponentImpl_Skinned* InMeshImpl)
{
	MeshImpl = InMeshImpl;
}

void FEntityWorldTransformModuleComponent::OnBeginExecution(float InDeltaTime)
{
	if (UMeshEntityComponentImpl_Skinned* Impl = MeshImpl.Get())
	{
		// GetTransform is protected on the impl; reach it through the IPrimitiveComponent override.
		const IPrimitiveComponent* AsPrimitive = static_cast<const IPrimitiveComponent*>(Impl);
		GetModuleInstance().GetOrAddComponent<FUAFMeshTransformComponent>().SetMeshTransform(AsPrimitive->GetTransform());
	}
}
