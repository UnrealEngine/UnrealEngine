// Copyright Epic Games, Inc. All Rights Reserved.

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
