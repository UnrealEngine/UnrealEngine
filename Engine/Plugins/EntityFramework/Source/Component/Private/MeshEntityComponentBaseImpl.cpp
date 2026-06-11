// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshEntityComponentBaseImpl.h"
#include "MeshEntityComponent.h"

//----------------------------------------------------------------------//
// UMeshEntityComponentBaseImpl
//----------------------------------------------------------------------//
verse::mesh_component* UMeshEntityComponentBaseImpl::GetMeshComponent() const
{
	return GetTypedOuter<verse::mesh_component>();
}

TNotNull<verse::mesh_component*> UMeshEntityComponentBaseImpl::GetMeshComponentChecked() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	checkf(MeshComponent, TEXT("Caller is expecting the mesh component to not be null"));
	return MeshComponent;
}

void UMeshEntityComponentBaseImpl::GetMaterialsFromComponent(TArray<TObjectPtr<UMaterialInterface>>& OutMaterials) const
{
	if (verse::mesh_component* MeshComponent = GetMeshComponent())
	{
		MeshComponent->GetUEMaterials(OutMaterials);
	}
}
