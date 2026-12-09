// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetComponentEditorUtilities/MeshAssetComponentEditorUtilities.h"

#include "Assets/AssetTypes.h"
#include "MeshEntityComponent.h"

FTopLevelAssetPath FMeshAssetComponentEditorUtilities::GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const
{
	const verse::mesh_component* MeshComponent = Cast<verse::mesh_component>(InComponent);
	// Read through GetSoftObjectPtr, which drops an asset cached for a previous path, so the asset GetAssetObjectFromComponent returns matches the path.
	return MeshComponent != nullptr
		? FTopLevelAssetPath(MeshComponent->Mesh->GetSoftObjectPtr().ToSoftObjectPath().ToString())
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