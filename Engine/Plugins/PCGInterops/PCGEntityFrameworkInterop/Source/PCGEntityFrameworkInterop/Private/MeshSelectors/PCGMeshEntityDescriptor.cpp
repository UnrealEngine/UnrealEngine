// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshEntityDescriptor.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetData.h"
#include "Components/AssetComponentHelpers.h"
#include "MeshEntityComponent.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshEntityDescriptor)

TSoftObjectPtr<UObject> FPCGMeshEntityDescriptorWrapper::GetMesh() const
{
	return Descriptor.StaticMesh;
}

FSoftObjectPath FPCGMeshEntityDescriptorWrapper::GetMeshPath() const
{
	return Descriptor.StaticMesh.ToSoftObjectPath();
}

void FPCGMeshEntityDescriptorWrapper::SetMeshPath(const FSoftObjectPath& InMeshPath)
{
	Descriptor.StaticMesh = TSoftObjectPtr<UStaticMesh>(InMeshPath);
}

void FPCGMeshEntityDescriptorWrapper::SetOverrideMaterials(TConstArrayView<TSoftObjectPtr<UMaterialInterface>> InOverrideMaterials)
{
	OverrideMaterials.Reset(InOverrideMaterials.Num());
	OverrideMaterials.Append(InOverrideMaterials.GetData(), InOverrideMaterials.Num());
}

FBox FPCGMeshEntityDescriptorWrapper::GetMeshBounds() const
{
	const UStaticMesh* StaticMesh = Descriptor.StaticMesh.Get();
	return StaticMesh ? StaticMesh->GetBoundingBox() : FBox(ForceInit);
}

#if WITH_EDITOR
bool FPCGMeshEntityDescriptorWrapper::IsMeshAssetSupported(const FAssetData& InAssetData) const
{
	return FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(InAssetData) != nullptr;
}
#endif // WITH_EDITOR
