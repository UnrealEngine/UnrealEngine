// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClothingAssetBase.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetExtension.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "UObject/ObjectMacros.h"

#include "SkeletalMeshBuildSettingsTestTypes.generated.h"

// A skeletal mesh that is built with the settings that SkeletalMeshBuildSettingsTests.cpp gives it, or that has none.
UCLASS(Partial, Transient, NotBlueprintable, HideDropdown)
class USkeletalMeshBuildSettingsTestMesh : public USkeletalMesh
{
	GENERATED_BODY()

public:
	TOptional<FSkinnedAssetBuildSettings> TestSettings;
};

UPARTIAL(USkeletalMeshBuildSettingsTestMesh)
struct FSkeletalMeshBuildSettingsTestExtension : public FSkinnedAssetExtension
{
	GENERATED_BODY()

	virtual TOptional<FSkinnedAssetBuildSettings> GetBuildSettings(const ITargetPlatform& TargetPlatform) const override;
};

// Clothing without a simulation mesh, whose render data has the id that SkeletalMeshBuildSettingsTests.cpp gives it.
UCLASS(Transient, NotBlueprintable, HideDropdown)
class USkeletalMeshBuildSettingsTestClothing : public UClothingAssetBase
{
	GENERATED_BODY()

public:
	void SetAssetGuid(const FGuid& InAssetGuid) { AssetGuid = InAssetGuid; }

	//~ Begin UClothingAssetBase Interface
	virtual bool BindToSkeletalMesh(USkeletalMesh* InSkelMesh, const int32 InMeshLodIndex, const int32 InSectionIndex, const int32 InAssetLodIndex) override { return false; }
	virtual void UnbindFromSkeletalMesh(USkeletalMesh* InSkelMesh, const int32 InMeshLodIndex, const int32 InSectionIndex) override {}
	virtual void UpdateAllLODBiasMappings(USkeletalMesh* SkeletalMesh) override {}
	virtual void GetSimulationMesh(const int32 InMeshLodIndex, TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices, TArray<float>& OutMaxDistances) const override {}
	virtual void RefreshBoneMapping(USkeletalMesh* InSkelMesh) override {}
	virtual void PostUpdateAllAssets() override {}
	virtual FGuid GetRenderDataKeyGuid() const override { return TestRenderDataGuid; }
	//~ End UClothingAssetBase Interface

	FGuid TestRenderDataGuid;
};
