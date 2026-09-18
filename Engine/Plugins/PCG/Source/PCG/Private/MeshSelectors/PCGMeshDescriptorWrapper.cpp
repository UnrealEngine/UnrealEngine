// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"

#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshDescriptorWrapper)

#if WITH_EDITOR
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
#endif // WITH_EDITOR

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
