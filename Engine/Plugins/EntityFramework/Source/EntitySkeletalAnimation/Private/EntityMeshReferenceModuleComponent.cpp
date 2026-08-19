// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMeshReferenceModuleComponent.h"

#include "MeshEntityComponentBaseImpl.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityMeshReferenceModuleComponent)

void FUAFEntityMeshReferenceModuleComponent::SetMeshImpl(UMeshEntityComponentBaseImpl* InMeshImpl)
{
	MeshImpl = InMeshImpl;
}

UMeshEntityComponentBaseImpl* FUAFEntityMeshReferenceModuleComponent::GetMeshImpl() const
{
	return MeshImpl.Get();
}
