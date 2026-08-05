// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshDescriptorWrapper)

FSoftObjectPath FPCGStaticMeshDescriptorWrapper::GetMeshPath() const
{
	return Descriptor.StaticMesh.ToSoftObjectPath();
}

const TArray<TSoftObjectPtr<UMaterialInterface>>& FPCGStaticMeshDescriptorWrapper::GetOverrideMaterials() const
{
	return Descriptor.OverrideMaterials;
}

FSoftObjectPath FPCGSkinnedMeshDescriptorWrapper::GetMeshPath() const
{
	return Descriptor.SkinnedAsset.ToSoftObjectPath();
}

const TArray<TSoftObjectPtr<UMaterialInterface>>& FPCGSkinnedMeshDescriptorWrapper::GetOverrideMaterials() const
{
	return Descriptor.OverrideMaterials;
}
