// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosUnifiedDeformableSolver/DeformableEmbeddedBindingsFacade.h"

namespace UE::Chaos::Deformable
{
	const FName FDeformableEmbeddedBindingsFacade::GroupName("DeformableEmbeddedBindings");
	const FName FDeformableEmbeddedBindingsFacade::TargetAssetGuidName("TargetAssetGuid");
	const FName FDeformableEmbeddedBindingsFacade::MeshIdName("MeshId");
	const FName FDeformableEmbeddedBindingsFacade::LODName("LOD");

	FDeformableEmbeddedBindingsFacade::FDeformableEmbeddedBindingsFacade(FManagedArrayCollection& InCollection)
		: ConstCollection(InCollection)
		, Collection(&InCollection)
		, TargetAssetGuidAttribute(InCollection, TargetAssetGuidName, GroupName)
		, MeshIdAttribute(InCollection, MeshIdName, GroupName)
		, LODAttribute(InCollection, LODName, GroupName)
	{
		DefineSchema();
	}

	FDeformableEmbeddedBindingsFacade::FDeformableEmbeddedBindingsFacade(const FManagedArrayCollection& InCollection)
		: ConstCollection(InCollection)
		, Collection(nullptr)
		, TargetAssetGuidAttribute(InCollection, TargetAssetGuidName, GroupName)
		, MeshIdAttribute(InCollection, MeshIdName, GroupName)
		, LODAttribute(InCollection, LODName, GroupName)
	{
	}

	void FDeformableEmbeddedBindingsFacade::DefineSchema()
	{
		check(!IsConst());
		TargetAssetGuidAttribute.Add();
		MeshIdAttribute.Add();
		LODAttribute.Add();
	}

	bool FDeformableEmbeddedBindingsFacade::IsValid() const
	{
		return TargetAssetGuidAttribute.IsValid() && MeshIdAttribute.IsValid() && LODAttribute.IsValid();
	}

	FName FDeformableEmbeddedBindingsFacade::MakeBindingMeshId(const FGuid& TargetAssetGuid, const FString& MeshId)
	{
		return FName(MeshId + TEXT("_") + TargetAssetGuid.ToString(EGuidFormats::Digits));
	}

	int32 FDeformableEmbeddedBindingsFacade::AddEmbedding(const FGuid& InTargetAssetGuid, const FString& InMeshId, int32 InLOD)
	{
		check(!IsConst());
		if (IsValid())
		{
			const int32 NewIndex = TargetAssetGuidAttribute.AddElements(1);
			TargetAssetGuidAttribute.Modify()[NewIndex] = InTargetAssetGuid;
			MeshIdAttribute.Modify()[NewIndex] = InMeshId;
			LODAttribute.Modify()[NewIndex] = InLOD;
			return NewIndex;
		}
		return INDEX_NONE;
	}

	void FDeformableEmbeddedBindingsFacade::GetEmbedding(int32 Index, FGuid& OutTargetAssetGuid, FString& OutMeshId, int32& OutLOD) const
	{
		if (IsValid() && TargetAssetGuidAttribute.IsValidIndex(Index))
		{
			OutTargetAssetGuid = TargetAssetGuidAttribute[Index];
			OutMeshId = MeshIdAttribute[Index];
			OutLOD = LODAttribute[Index];
		}
	}

	int32 FDeformableEmbeddedBindingsFacade::NumEmbeddings() const
	{
		return TargetAssetGuidAttribute.IsValid() ? TargetAssetGuidAttribute.Num() : 0;
	}
}
