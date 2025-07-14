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
	// Simple interface to unify FStaticMaterial and FSkeletalMaterial for the builder's purposes
	struct FMaterialInfo : public FStaticMaterial
	{
		FMaterialInfo() = default;
		ENGINE_API FMaterialInfo(const FStaticMaterial& StaticMaterial);
		ENGINE_API FMaterialInfo(const FSkeletalMaterial& SkeletalMaterial);

		ENGINE_API operator FSkeletalMaterial() const;
	};

	friend FArchive& operator<<(FArchive& Ar, FNaniteAssemblyDataBuilder& Builder);

	FNaniteAssemblyDataBuilder() {}
	
	const FNaniteAssemblyData& GetData() const { return AssemblyData; }

	ENGINE_API int32 AddPart(const FSoftObjectPath& MeshPath);
	ENGINE_API int32 FindPart(const FSoftObjectPath& MeshPath);
	ENGINE_API int32 FindOrAddPart(const FSoftObjectPath& MeshPath);
	
	ENGINE_API int32 AddNode(
		int32 PartIndex,
		const FTransform3f& Transform = FTransform3f::Identity,
		ENaniteAssemblyNodeTransformSpace TransformSpace = ENaniteAssemblyNodeTransformSpace::Local,
		TArrayView<const FNaniteAssemblyBoneInfluence> AttachWeights = {}
	);

	const TArray<FMaterialInfo>& GetMaterials() const { return Materials; };
	int32 AddMaterial(const FMaterialInfo& MaterialInfo) { return Materials.Add(MaterialInfo); }
	ENGINE_API void SetNumMaterials(int32 NumMaterials);
	ENGINE_API void SetMaterial(int32 MaterialIndex, const FMaterialInfo& MaterialInfo);
		
	ENGINE_API void RemapPartMaterial(int32 PartIndex, int32 LocalMaterialIndex, int32 MaterialIndex);
	ENGINE_API void RemapBaseMeshMaterial(int32 LocalMaterialIndex, int32 MaterialIndex);

	ENGINE_API void ApplyToStaticMesh(UStaticMesh& TargetMesh, bool bFinalizeMesh = true);
	ENGINE_API void ApplyToSkeletalMesh(USkeletalMesh& TargetMesh);

private:
	FNaniteAssemblyData AssemblyData;
	TArray<FMaterialInfo> Materials;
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
