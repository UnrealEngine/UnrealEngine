// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClothingAssetBase.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/SkinnedAssetExtension.h"
#include "Rendering/SkeletalMeshModel.h"

#include "SkeletalMeshExtensionTestTypes.generated.h"

/** An asset type without a partial that derives from FSkinnedAssetExtension. Its packages end with data that it can't read. */
UCLASS(HideDropdown)
class USkinnedAssetExtensionTestAsset : public USkinnedAsset
{
	GENERATED_BODY()

public:
	static constexpr int32 EndSize = 64;

	virtual void Serialize(FArchive& Ar) override
	{
		Super::Serialize(Ar);

		if (Ar.IsSaving())
		{
			uint8 End[EndSize] = {};
			Ar.Serialize(End, EndSize);
		}
		else if (Ar.IsLoading())
		{
			const int64 Start = Ar.Tell();
			GetPartial<FSkinnedAssetExtension>().SerializeEnd(Ar);
			NumSkippedBytes = Ar.Tell() - Start;
		}
	}

	virtual void PostLoad() override
	{
		// USkinnedAsset's builds the mesh, which this asset doesn't have
		UStreamableRenderAsset::PostLoad();
	}

	// The functions that USkinnedAsset declares with PURE_VIRTUAL, for a mesh without LODs. Builds with CHECK_PUREVIRTUALS need all of them.
	virtual FReferenceSkeleton& GetRefSkeleton() override { return RefSkeleton; }
	virtual const FReferenceSkeleton& GetRefSkeleton() const override { return RefSkeleton; }
	virtual FSkeletalMeshLODInfo* GetLODInfo(int32 Index) override { return nullptr; }
	virtual const FSkeletalMeshLODInfo* GetLODInfo(int32 Index) const override { return nullptr; }
	virtual FMatrix GetComposedRefPoseMatrix(int32 InBoneIndex) const override { return FMatrix::Identity; }
	virtual const FMeshUVChannelInfo* GetUVChannelData(int32 MaterialIndex) const override { return nullptr; }
	virtual bool GetSupportRayTracing() const override { return false; }
	virtual int32 GetRayTracingMinLOD() const override { return 0; }
	virtual TArray<FMatrix44f>& GetRefBasesInvMatrix() override { return RefBasesInvMatrix; }
	virtual const TArray<FMatrix44f>& GetRefBasesInvMatrix() const override { return RefBasesInvMatrix; }
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual TArray<FSkeletalMeshLODInfo>& GetLODInfoArray() override { return LODInfos; }
	virtual const TArray<FSkeletalMeshLODInfo>& GetLODInfoArray() const override { return LODInfos; }
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	virtual FSkeletalMeshRenderData* GetResourceForRendering() const override { return nullptr; }
	virtual int32 GetDefaultMinLod() const override { return 0; }
	virtual const FPerPlatformInt& GetMinLod() const override { return MinLod; }
	virtual TArray<FSkeletalMaterial>& GetMaterials() override { return Materials; }
	virtual const TArray<FSkeletalMaterial>& GetMaterials() const override { return Materials; }
	virtual int32 GetLODNum() const override { return 0; }
	virtual bool IsMaterialUsed(int32 MaterialIndex) const override { return false; }
	virtual FBoxSphereBounds GetBounds() const override { return FBoxSphereBounds(ForceInit); }
	virtual bool HasHalfEdgeBuffer(int32 LODIndex) const override { return false; }
	virtual UMaterialInterface* GetOverlayMaterial() const override { return nullptr; }
	virtual float GetOverlayMaterialMaxDrawDistance() const override { return 0.0f; }
	virtual bool IsValidLODIndex(int32 Index) const override { return false; }
	virtual int32 GetMinLodIdx(bool bForceLowestLODIdx = false) const override { return 0; }
	virtual bool NeedCPUData(int32 LODIndex) const override { return false; }
	virtual bool GetHasVertexColors() const override { return false; }
	virtual int32 GetPlatformMinLODIdx(const ITargetPlatform* TargetPlatform) const override { return 0; }
	virtual const FPerPlatformBool& GetDisableBelowMinLodStripping() const override { return DisableBelowMinLodStripping; }
#if WITH_EDITOR
	virtual FString BuildDerivedDataKey(const ITargetPlatform* TargetPlatform) override { return FString(); }
	virtual bool IsInitialBuildDone() const override { return false; }
	virtual bool GetEnableLODStreaming(const ITargetPlatform* TargetPlatform) const override { return false; }
	virtual int32 GetMaxNumStreamedLODs(const ITargetPlatform* TargetPlatform) const override { return 0; }
	virtual int32 GetMaxNumOptionalLODs(const ITargetPlatform* TargetPlatform) const override { return 0; }
	virtual FSkeletalMeshModel* GetImportedModel() const override { return nullptr; }
#endif

	UPROPERTY()
	int32 Value = 0;

	int64 NumSkippedBytes = 0;

private:
	FReferenceSkeleton RefSkeleton;
	TArray<FMatrix44f> RefBasesInvMatrix;
	TArray<FSkeletalMeshLODInfo> LODInfos;
	TArray<FSkeletalMaterial> Materials;
	FPerPlatformInt MinLod;
	FPerPlatformBool DisableBelowMinLodStripping;
};

/** Clothing that counts the calls it gets. */
UCLASS(HideDropdown)
class USkeletalMeshExtensionTestClothing : public UClothingAssetBase
{
	GENERATED_BODY()

public:
	void SetGuids(const FGuid& InAssetGuid, const FGuid& InRenderDataKeyGuid)
	{
		AssetGuid = InAssetGuid;
		RenderDataKeyGuid = InRenderDataKeyGuid;
	}

	virtual void PostLoad() override
	{
		Super::PostLoad();
		++NumPostLoads;
	}

	virtual FGuid GetRenderDataKeyGuid() const override
	{
		return RenderDataKeyGuid;
	}

	virtual void GetSkinnedAssetDependencies(TArray<USkinnedAsset*>& OutDependencies) const override
	{
		OutDependencies.Append(Dependencies);
	}

	virtual void UpdateAllLODBiasMappings(USkeletalMesh* SkeletalMesh) override
	{
		++NumLODBiasUpdates;
		ModelGuidAtLODBiasUpdate = SkeletalMesh->GetImportedModel()->SkeletalMeshModelGUID;
	}

	virtual void UnbindFromSkeletalMesh(USkeletalMesh* InSkelMesh, const int32 InMeshLodIndex, const int32 InSectionIndex) override
	{
		++NumUnbinds;
	}

	// The other functions that UClothingAssetBase declares with PURE_VIRTUAL. Builds with CHECK_PUREVIRTUALS need all of them.
	virtual bool BindToSkeletalMesh(USkeletalMesh* InSkelMesh, const int32 InMeshLodIndex, const int32 InSectionIndex, const int32 InAssetLodIndex) override { return false; }
	virtual void GetSimulationMesh(const int32 InMeshLodIndex, TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices, TArray<float>& OutMaxDistances) const override {}
	virtual void RefreshBoneMapping(USkeletalMesh* InSkelMesh) override {}
	virtual void PostUpdateAllAssets() override {}

	TArray<USkinnedAsset*> Dependencies;
	FGuid RenderDataKeyGuid;
	FGuid ModelGuidAtLODBiasUpdate;
	int32 NumPostLoads = 0;
	int32 NumLODBiasUpdates = 0;
	int32 NumUnbinds = 0;
};
