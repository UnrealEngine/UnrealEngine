// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"

#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshDescriptorWrapper)

UClass* FPCGMeshDescriptorWrapperBase::GetMeshAssetClass() const
{
	const UScriptStruct* DescriptorStruct = GetDescriptorStruct();
	const FProperty* MeshProperty = DescriptorStruct ? DescriptorStruct->FindPropertyByName(GetMeshPropertyName()) : nullptr;

	if (const FSoftObjectProperty* MeshSoftObjectProperty = CastField<FSoftObjectProperty>(MeshProperty))
	{
		return MeshSoftObjectProperty->PropertyClass;
	}

	return nullptr;
}

void FPCGMeshDescriptorWrapperBase::GetAssetsToLoad(TArray<FSoftObjectPath>& OutPaths) const
{
	const FSoftObjectPath MeshPath = GetMesh().ToSoftObjectPath();
	if (!MeshPath.IsNull())
	{
		OutPaths.Add(MeshPath);
	}

	for (const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial : GetOverrideMaterials())
	{
		if (!OverrideMaterial.IsNull())
		{
			OutPaths.Add(OverrideMaterial.ToSoftObjectPath());
		}
	}
}

TSoftObjectPtr<UObject> FPCGStaticMeshDescriptorWrapper::GetMesh() const
{
	return Descriptor.StaticMesh;
}

FSoftObjectPath FPCGStaticMeshDescriptorWrapper::GetMeshPath() const
{
	return Descriptor.StaticMesh.ToSoftObjectPath();
}

void FPCGStaticMeshDescriptorWrapper::SetMeshPath(const FSoftObjectPath& InMeshPath)
{
	Descriptor.StaticMesh = TSoftObjectPtr<UStaticMesh>(InMeshPath);
}

const TArray<TSoftObjectPtr<UMaterialInterface>>& FPCGStaticMeshDescriptorWrapper::GetOverrideMaterials() const
{
	return Descriptor.OverrideMaterials;
}

void FPCGStaticMeshDescriptorWrapper::SetOverrideMaterials(TConstArrayView<TSoftObjectPtr<UMaterialInterface>> InOverrideMaterials)
{
	Descriptor.OverrideMaterials.Reset(InOverrideMaterials.Num());
	Descriptor.OverrideMaterials.Append(InOverrideMaterials.GetData(), InOverrideMaterials.Num());
}

bool FPCGStaticMeshDescriptorWrapper::GetReverseCulling() const
{
	return Descriptor.bReverseCulling;
}

void FPCGStaticMeshDescriptorWrapper::SetReverseCulling(bool bInReverseCulling)
{
	Descriptor.bReverseCulling = bInReverseCulling;
}

FBox FPCGStaticMeshDescriptorWrapper::GetMeshBounds() const
{
	const UStaticMesh* StaticMesh = Descriptor.StaticMesh.Get();
	return StaticMesh ? StaticMesh->GetBoundingBox() : FBox(ForceInit);
}

TSoftObjectPtr<UObject> FPCGSkinnedMeshDescriptorWrapper::GetMesh() const
{
	return Descriptor.SkinnedAsset;
}

FSoftObjectPath FPCGSkinnedMeshDescriptorWrapper::GetMeshPath() const
{
	return Descriptor.SkinnedAsset.ToSoftObjectPath();
}

void FPCGSkinnedMeshDescriptorWrapper::SetMeshPath(const FSoftObjectPath& InMeshPath)
{
	Descriptor.SkinnedAsset = TSoftObjectPtr<USkinnedAsset>(InMeshPath);
}

const TArray<TSoftObjectPtr<UMaterialInterface>>& FPCGSkinnedMeshDescriptorWrapper::GetOverrideMaterials() const
{
	return Descriptor.OverrideMaterials;
}

void FPCGSkinnedMeshDescriptorWrapper::SetOverrideMaterials(TConstArrayView<TSoftObjectPtr<UMaterialInterface>> InOverrideMaterials)
{
	Descriptor.OverrideMaterials.Reset(InOverrideMaterials.Num());
	Descriptor.OverrideMaterials.Append(InOverrideMaterials.GetData(), InOverrideMaterials.Num());
}

FBox FPCGSkinnedMeshDescriptorWrapper::GetMeshBounds() const
{
	const USkinnedAsset* SkinnedAsset = Descriptor.SkinnedAsset.Get();
	return SkinnedAsset ? SkinnedAsset->GetBounds().GetBox() : FBox(ForceInit);
}

void FPCGSkinnedMeshDescriptorWrapper::GetAssetsToLoad(TArray<FSoftObjectPath>& OutPaths) const
{
	FPCGMeshDescriptorWrapperBase::GetAssetsToLoad(OutPaths);

	if (!Descriptor.TransformProvider.IsNull())
	{
		OutPaths.Add(Descriptor.TransformProvider.ToSoftObjectPath());
	}
}

TSoftObjectPtr<UTransformProviderData> FPCGSkinnedMeshDescriptorWrapper::GetTransformProvider() const
{
	return Descriptor.TransformProvider;
}

