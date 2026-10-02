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

UObject* FMeshAssetComponentEditorUtilities::GetAssetObjectFromComponent(TNotNull<const verse::component*> InComponent) const
{
	const verse::mesh_component* MeshComponent = Cast<verse::mesh_component>(InComponent);
	return MeshComponent != nullptr ? MeshComponent->GetUEAsset() : nullptr;
}

FName FMeshAssetComponentEditorUtilities::GetAssetPropertyName() const
{
	return "Mesh";
}