// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/SkeletalMesh.h"
#include "UObject/SoftObjectPtr.h"

#include "DirectMeshControlUtilities.generated.h"

#define UE_API DIRECTMESHCONTROL_API

class UMaterialInstanceDynamic;
class UOptimusDeformer;
class UMaterial;

namespace UE::Geometry
{
	class FDynamicMesh3;
}

/**
 * FGroupSubMeshes
 */

USTRUCT()
struct UE_API FGroupSubMeshes
{
	GENERATED_BODY()
	
	void Rebuild(USkeletalMesh* InSkeletalMesh, const UE::Geometry::FDynamicMesh3* Mesh, const FName LayerName);
	void Reset();

	const TArray<TObjectPtr<USkeletalMesh>>& GetSubSkeletalMeshes() const;
	const TMap<int32, int32>& GetGroupIdToSubMesh() const;
	
private:
	
	UPROPERTY()
	TArray<TObjectPtr<USkeletalMesh>> SubSkeletalMeshes;
	UPROPERTY()
	TMap<int32, int32> GroupIdToSubMesh;
};

/**
 * FSubSkeletalMeshData
 */

USTRUCT()
struct FSubSkeletalMeshData
{
	GENERATED_BODY()
	
	FSubSkeletalMeshData() = default;
	
	FSubSkeletalMeshData(USkeletalMesh* InSkeletalMesh, const FName InLayerName)
		: SkeletalMesh(InSkeletalMesh)
		, LayerName(InLayerName)
	{}

	UPROPERTY()
	TSoftObjectPtr<USkeletalMesh> SkeletalMesh = nullptr;
	
	UPROPERTY()
	FName LayerName = NAME_None;
	
	UPROPERTY()
	uint32 Hash = 0;
	
	UPROPERTY()
	FGroupSubMeshes GroupSubMeshes;

	friend FORCEINLINE uint32 GetTypeHash(const FSubSkeletalMeshData& Data)
	{
		return HashCombine(GetTypeHash(Data.SkeletalMesh), GetTypeHash(Data.LayerName));
	}

	bool operator ==(const FSubSkeletalMeshData& Other) const
	{
		return SkeletalMesh == Other.SkeletalMesh && LayerName == Other.LayerName;
	}
};

/**
 * 
 */

namespace UE::DMC
{
	UE_API bool UseMaterialHover();
	UE_API const FGroupSubMeshes& GetSubMeshes(USkeletalMesh* InSkeletalMesh, const Geometry::FDynamicMesh3* Mesh, const FName LayerName);
	UE_API const FName& GetSubToSourceAttrName();
	UE_API const FName& GetColorVarName();
	UE_API UMaterial* GetMaterial();
	UE_API UOptimusDeformer* GetDeformer();
}
	
#undef UE_API
