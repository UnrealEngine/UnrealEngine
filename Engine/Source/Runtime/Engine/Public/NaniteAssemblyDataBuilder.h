// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

#include "Engine/NaniteAssemblyData.h"
#include "Engine/StaticMesh.h"	// Fix for non-unity build

struct FStaticMaterial;

/** Helper class for building a Nanite assembly */
class ENGINE_API FNaniteAssemblyDataBuilder
{
public:
	friend FArchive& operator<<(FArchive& Ar, FNaniteAssemblyDataBuilder& Builder);

	FNaniteAssemblyDataBuilder() {}
	
	const FNaniteAssemblyData& GetData() const { return AssemblyData; }

	int32 AddPart(const FSoftObjectPath& StaticMeshPath);
	int32 FindPart(const FSoftObjectPath& StaticMeshPath);
	int32 FindOrAddPart(const FSoftObjectPath& StaticMeshPath);
	
	int32 AddNode(
		int32 PartIndex,
		const FMatrix44f& LocalTransform = FMatrix44f::Identity,
		int32 ParentNodeIndex = INDEX_NONE
	);

	const TArray<FStaticMaterial>& GetMaterials() const { return Materials; };
	int32 AddMaterial(const FStaticMaterial& StaticMaterial) { return Materials.Add(StaticMaterial); }
	void SetNumMaterials(int32 NumMaterials);
	void SetMaterial(int32 MaterialIndex, const FStaticMaterial& StaticMaterial);
		
	void RemapPartMaterial(int32 PartIndex, int32 LocalMaterialIndex, int32 MaterialIndex);
	void RemapBaseMeshMaterial(int32 LocalMaterialIndex, int32 MaterialIndex);

	void ApplyToStaticMesh(UStaticMesh& TargetMesh, bool bFinalizeMesh = true);

private:
	FNaniteAssemblyData AssemblyData;
	TArray<FStaticMaterial> Materials;
	TArray<int32> BaseMeshMaterialRemap;
};

inline FArchive& operator<<(FArchive& Ar, FNaniteAssemblyDataBuilder& Builder)
{
	Ar << Builder.AssemblyData;
	Ar << Builder.Materials;
	Ar << Builder.BaseMeshMaterialRemap;

	return Ar;
}

#endif // WITH_EDITOR