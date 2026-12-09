// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMeshReferenceModuleComponent.h"

#include "MeshEntityComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityMeshReferenceModuleComponent)

void FUAFEntityMeshReferenceModuleComponent::SetMeshComponent(verse::mesh_component* InMeshComponent)
{
	MeshComponent = InMeshComponent;
}

verse::mesh_component* FUAFEntityMeshReferenceModuleComponent::GetMeshComponent() const
{
	return MeshComponent.Get();
}
