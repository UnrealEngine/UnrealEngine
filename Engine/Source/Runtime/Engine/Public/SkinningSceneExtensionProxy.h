// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PrimitiveSceneProxy.h"
#include "SkeletalRenderPublic.h"

class USkinnedAsset;
class FSkeletalMeshRenderData;
class UTransformProviderData;
class FTransformProviderRenderProxy;
struct FSkinnedMeshSceneProxyDesc;
struct FInstancedSkinnedMeshSceneProxyDesc;

class FSkinningSceneExtensionProxy
{
public:
	ENGINE_API FSkinningSceneExtensionProxy(const FSkeletalMeshObject* InMeshObject, const USkinnedAsset* InSkinnedAsset, bool bAllowScaling);

	virtual ~FSkinningSceneExtensionProxy() = default;

	inline const USkinnedAsset* GetSkinnedAsset() const
	{
		return SkinnedAsset;
	}

	const FSkeletalMeshObject* GetMeshObject() const
	{
		return MeshObject;
	}

	TConstArrayView<uint32> GetBoneHierarchy() const
	{
		return BoneHierarchy;
	}

	TConstArrayView<float> GetBoneObjectSpace() const
	{
		return BoneObjectSpace;
	}

	uint32 GetMaxBoneTransformCount() const
	{
		return MaxBoneTransformCount;
	}

	uint32 GetMaxBoneHierarchyCount() const
	{
		return MaxBoneTransformCount;
	}

	uint32 GetMaxBoneObjectSpaceCount() const
	{
		return GetBoneTransformStorageMode() == EBoneTransformStorageMode::BoneMap ? 0 : MaxBoneTransformCount;
	}

	uint32 GetMaxBoneInfluenceCount() const
	{
		return MaxBoneInfluenceCount;
	}

	uint32 GetUniqueAnimationCount() const
	{
		return UniqueAnimationCount;
	}

	uint32 GetLOD() const
	{
		check(LODIndex != InvalidLODIndex);
		return LODIndex;
	}

	bool HasScale() const
	{
		return bHasScale;
	}

	bool UseSkeletonBatching() const
	{
		return bUseSkeletonBatching;
	}

	bool UseInstancing() const
	{
		return bUseInstancing;
	}

	EBoneTransformStorageMode GetBoneTransformStorageMode() const
	{
		return BoneTransformStorageMode;
	}

	// TODO: TEMP - Move to shared location with GPU
	uint32 GetObjectSpaceFloatCount() const
	{
		return 4 /* quat */ + 3 /* XYZ translation */ + (HasScale() ? 3 : 0 /* XYZ scale */);
	}

	bool SetLOD(int32 InLODIndex)
	{
		const bool bInitForBoneMap = BoneTransformStorageMode == EBoneTransformStorageMode::BoneMap && LODIndex != InLODIndex;
		LODIndex = (uint16)InLODIndex;
		if (bInitForBoneMap)
		{
			InitForBoneMapStorage();
			return true;
		}
		return false;
	}

	virtual void CreateRenderThreadResources(FSceneInterface& Scene, FRHICommandListBase& RHICmdList) {}

	virtual void DestroyRenderThreadResources() {}

	virtual const FGuid& GetTransformProviderId() const;

	virtual TConstArrayView<uint64> GetAnimationProviderData(bool &bOutValid) const;

protected:
	void InitForDirectStorage(bool bAllowScaling);
	ENGINE_API void InitForBoneMapStorage();

	static const uint16 InvalidLODIndex = TNumericLimits<uint16>::Max();

	const USkinnedAsset* SkinnedAsset = nullptr;
	const FSkeletalMeshObject* MeshObject = nullptr;

	TArray<uint32> BoneHierarchy;
	TArray<float> BoneObjectSpace;

	uint16 MaxBoneTransformCount        = 0u;
	uint16 MaxBoneInfluenceCount        = 0u;
	uint16 UniqueAnimationCount         = 1u;
	uint16 LODIndex                     = InvalidLODIndex;

	EBoneTransformStorageMode BoneTransformStorageMode = EBoneTransformStorageMode::Direct;

	uint8 bHasScale            : 1 = false;
	uint8 bUseSkeletonBatching : 1 = false;
	uint8 bUseInstancing       : 1 = false;
};

class FInstancedSkinningSceneExtensionProxy : public FSkinningSceneExtensionProxy
{
public:
	ENGINE_API FInstancedSkinningSceneExtensionProxy(TObjectPtr<UTransformProviderData> InTransformProvider, const FSkeletalMeshObject* InMeshObject, const USkinnedAsset* InSkinnedAsset, bool bAllowScaling);

	ENGINE_API void CreateRenderThreadResources(FSceneInterface& Scene, FRHICommandListBase& RHICmdList);
	ENGINE_API void DestroyRenderThreadResources();

	ENGINE_API TConstArrayView<uint64> GetAnimationProviderData(bool& bOutValid) const override;

	ENGINE_API const FGuid& GetTransformProviderId() const override;

protected:
	TObjectPtr<UTransformProviderData> TransformProvider;
	FTransformProviderRenderProxy* TransformProviderProxy = nullptr;
	FGuid TransformProviderId;
};