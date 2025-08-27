// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

#include "Engine/NaniteAssemblyData.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"

/** Helper class for building a Nanite assembly */
class FNaniteAssemblyDataBuilder
{
public:
	struct FMaterialSlot
	{
		int32 MaterialSlotGroup = INDEX_NONE;
		TObjectPtr<UMaterialInterface> Material;
	};

	friend FArchive& operator<<(FArchive& Ar, FNaniteAssemblyDataBuilder& Builder);

	FNaniteAssemblyDataBuilder() { Reset(); }
	ENGINE_API void Reset();
	
	const FNaniteAssemblyData& GetData() const { return AssemblyData; }

	ENGINE_API int32 AddPart(const FSoftObjectPath& MeshPath, int32 MaterialSlotGroup = 0);
	ENGINE_API int32 FindPart(const FSoftObjectPath& MeshPath);
	ENGINE_API int32 FindOrAddPart(const FSoftObjectPath& MeshPath, int32 MaterialSlotGroup = 0);
	
	ENGINE_API int32 AddNode(
		int32 PartIndex,
		const FTransform3f& Transform = FTransform3f::Identity,
		ENaniteAssemblyNodeTransformSpace TransformSpace = ENaniteAssemblyNodeTransformSpace::Local,
		TArrayView<const FNaniteAssemblyBoneInfluence> AttachWeights = {}
	);

	ENGINE_API int32 AddMaterialSlotGroup();
	const int32 NumMaterialSlotGroups() const { return MaterialSlotGroups.Num(); }
	const TArray<FMaterialSlot>& GetMaterialSlots(int32 MaterialSlotGroup = 0) const { return MaterialSlotGroups[MaterialSlotGroup]; };

	int32 AddMaterialSlot(int32 MaterialSlotGroup, TObjectPtr<UMaterialInterface> Material = {})
	{
		return MaterialSlotGroups[MaterialSlotGroup].Add( { MaterialSlotGroup, Material });
	}
	int32 AddMaterialSlot(TObjectPtr<UMaterialInterface> Material = {}) { return AddMaterialSlot(0, Material); }
	
	ENGINE_API void SetNumMaterialSlots(int32 MaterialSlotGroup, int32 NumMaterialSlots);
	void SetNumMaterialSlots(int32 NumMaterialSlots) { SetNumMaterialSlots(0, NumMaterialSlots); }

	void SetMaterial(int32 MaterialSlotGroup, int32 MaterialSlotIndex, TObjectPtr<UMaterialInterface> Material)
	{
		MaterialSlotGroups[MaterialSlotGroup][MaterialSlotIndex].Material = Material;
	}
	void SetMaterial(int32 MaterialSlotIndex, TObjectPtr<UMaterialInterface> Material) { SetMaterial(0, MaterialSlotIndex, Material); }

	ENGINE_API void RemapPartMaterial(int32 PartIndex, int32 LocalMaterialIndex, int32 MaterialIndex);
	ENGINE_API void RemapBaseMeshMaterial(int32 LocalMaterialIndex, int32 MaterialIndex);

	ENGINE_API bool ApplyToStaticMesh(
		UStaticMesh& TargetMesh,
		const UStaticMesh::FCommitMeshDescriptionParams& CommitParams = UStaticMesh::FCommitMeshDescriptionParams()
	);
	
	ENGINE_API bool ApplyToSkeletalMesh(
		USkeletalMesh& TargetMesh,
		const USkeletalMesh::FCommitMeshDescriptionParams& CommitParams = USkeletalMesh::FCommitMeshDescriptionParams()
	);

private:
	int32 RemapBaseMaterialIndex(int32 MaterialIndex, int32 NumMaterialSlots);
	void FinalizeMaterialSlots(
		const TArray<FName>& PreviousNames,
		FNaniteAssemblyData& InOutData,
		FMeshDescription& InOutMeshDescription,
		TArray<FMaterialSlot>& OutMaterialSlots,
		TArray<FName>& OutSlotNames
	);

private:
	using FMaterialSlotGroup = TArray<FMaterialSlot>;

	FNaniteAssemblyData AssemblyData;
	TArray<FMaterialSlotGroup> MaterialSlotGroups;
	TArray<int32> PartMaterialSlotGroups;
	TArray<int32> BaseMeshMaterialRemap;
};

inline FArchive& operator<<(FArchive& Ar, FNaniteAssemblyDataBuilder::FMaterialSlot& Slot)
{
	Ar << Slot.MaterialSlotGroup;
	Ar << Slot.Material;

	return Ar;
}

inline FArchive& operator<<(FArchive& Ar, FNaniteAssemblyDataBuilder& Builder)
{
	Ar << Builder.AssemblyData;
	Ar << Builder.MaterialSlotGroups;
	Ar << Builder.PartMaterialSlotGroups;
	Ar << Builder.BaseMeshMaterialRemap;

	return Ar;
}

#endif // WITH_EDITOR
