// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "UObject/SoftObjectPtr.h"

#include "PCGMeshEntityDescriptor.generated.h"

class UMaterialInterface;
class UStaticMesh;

/** Mesh and properties given to the mesh_component of each spawned mesh entity. */
USTRUCT(BlueprintType)
struct FPCGMeshEntityComponentDescriptor
{
	GENERATED_BODY()

	/** Must be a mesh Verse has a mesh_component class for. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Mesh, meta = (GetAssetFilter = "ShouldFilterMeshAsset"))
	TSoftObjectPtr<UStaticMesh> StaticMesh;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings)
	bool bCollidable = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings)
	bool bQueryable = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings)
	bool bVisible = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	bool bHiddenInGame = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	bool bCastShadow = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	bool bCastShadowAsTwoSided = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	bool bCastHiddenShadow = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	bool bAffectDynamicIndirectLighting = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	bool bAffectIndirectLightingWhileHidden = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	bool bReceivesDecals = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	int64 TranslucencySortPriority = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal")
	bool bNeverDistanceCull = false;
};

USTRUCT(DisplayName = "Mesh Entity")
struct FPCGMeshEntityDescriptorWrapper : public FPCGMeshDescriptorWrapperBase
{
	GENERATED_BODY()

	// ~Begin FPCGMeshDescriptorWrapperBase interface
	virtual TSoftObjectPtr<UObject> GetMesh() const override;
	virtual FSoftObjectPath GetMeshPath() const override;
	virtual void SetMeshPath(const FSoftObjectPath& InMeshPath) override;
	virtual const TArray<TSoftObjectPtr<UMaterialInterface>>& GetOverrideMaterials() const override { return OverrideMaterials; }
	virtual void SetOverrideMaterials(TConstArrayView<TSoftObjectPtr<UMaterialInterface>> InOverrideMaterials) override;
	virtual void PostLoadFixup(UObject* Owner) override {}
	virtual FName GetMeshPropertyName() const override { return GET_MEMBER_NAME_CHECKED(FPCGMeshEntityComponentDescriptor, StaticMesh); }
	virtual const UScriptStruct* GetDescriptorStruct() const override { return FPCGMeshEntityComponentDescriptor::StaticStruct(); }
	virtual void* GetMutableDescriptorPtr() override { return &Descriptor; }
	virtual FBox GetMeshBounds() const override;
#if WITH_EDITOR
	virtual bool IsMeshAssetSupported(const FAssetData& InAssetData) const override;
#endif // WITH_EDITOR
	// ~End FPCGMeshDescriptorWrapperBase interface

	UPROPERTY(EditAnywhere, Category = Settings)
	FPCGMeshEntityComponentDescriptor Descriptor;

	/** Material overrides picked by the mesh selector, by material slot. */
	TArray<TSoftObjectPtr<UMaterialInterface>> OverrideMaterials;
};
