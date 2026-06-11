// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetComponentEditorUtilities/MeshAssetComponentEditorUtilities.h"

#include "Assets/AssetTypes.h"
#include "MeshEntityComponent.h"

FTopLevelAssetPath FMeshAssetComponentEditorUtilities::GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const
{
	const verse::mesh_component* MeshComponent = Cast<verse::mesh_component>(InComponent);
	return MeshComponent != nullptr
		? FTopLevelAssetPath(MeshComponent->Mesh->GetAssetPath().ToString()) 
		: FTopLevelAssetPath();
}

FName FMeshAssetComponentEditorUtilities::GetAssetPropertyName() const
{
	return "Mesh";
}