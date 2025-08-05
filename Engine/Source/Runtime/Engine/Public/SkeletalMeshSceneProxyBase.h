// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PrimitiveSceneProxy.h"

class FSkeletalMeshObject;
class USkinnedAsset;
class FSkeletalMeshRenderData;

class FSkeletalMeshSceneProxyBase
{
public:
	ENGINE_API FSkeletalMeshSceneProxyBase(
		FSkeletalMeshObject* InMeshObject,
		const USkinnedAsset* InSkinnedAsset,
		const FSkeletalMeshRenderData* InRenderData,
		bool bAllowScaling);

	virtual ~FSkeletalMeshSceneProxyBase() = default;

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

	uint32 GetMaxBoneInfluenceCount() const
	{
		return MaxBoneInfluenceCount;
	}

	uint32 GetUniqueAnimationCount() const
	{
		return UniqueAnimationCount;
	}

	bool HasScale() const
	{
		return bHasScale;
	}

	inline bool UseSkeletonBatching() const
	{
		return bUseSkeletonBatching;
	}

	// TODO: TEMP - Move to shared location with GPU
	uint32 GetObjectSpaceFloatCount() const
	{
		return 4 /* quat */ + 3 /* XYZ translation */ + (HasScale() ? 3 : 0 /* XYZ scale */);
	}

	ENGINE_API const FGuid& GetTransformProviderId() const;

	virtual const TConstArrayView<uint64> GetAnimationProviderData(bool& bOutValid) const
	{
		bOutValid = true;
		return TConstArrayView<uint64>();
	}

protected:
	const USkinnedAsset* SkinnedAsset = nullptr;
	FSkeletalMeshObject* MeshObject = nullptr;

	FGuid TransformProviderId;

	TArray<uint32> BoneHierarchy;
	TArray<float> BoneObjectSpace;

	uint16 MaxBoneTransformCount = 0u;
	uint16 MaxBoneInfluenceCount = 0u;
	uint16 UniqueAnimationCount  = 1u;
	uint8  NumLODs               = 1u;

	uint8 bHasScale : 1 = false;
	uint8 bUseSkeletonBatching : 1 = false;
};