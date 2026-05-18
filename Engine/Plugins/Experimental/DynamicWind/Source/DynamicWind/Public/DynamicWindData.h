// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimTrackPool.h"
#include "Animation/TransformProviderData.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "DynamicWindSubsystem.h"
#include "HAL/CriticalSection.h"
#include "Math/Vector.h"
#include "Shared/DynamicWindCommon.h"
#include "Templates/UniquePtr.h"

#include "DynamicWindData.generated.h"

class FInstancedSkinningSceneExtensionProxy;
class UDynamicWindSkeletalData;
class UInstancedSkinnedMeshComponent;
class USkeleton;
class USkinnedAsset;

struct FDynamicWindTrackPackedData
{
	FTransform3f InstanceToWorld = FTransform3f::Identity;

	void SetData(const FDynamicWindTrackPackedData& Other)
	{
		InstanceToWorld = Other.InstanceToWorld;
	}
};

using FDynamicWindTrackPool = TAnimTrackPool<FDynamicWindTrackPackedData>;

// Render-thread side data for UDynamicWindDataInstance.
struct FDynamicWindRenderData
{
	FDynamicWindTrackPool TrackPool;
	uint32 AssetUniqueId = 0;
	uint32 NumBones = 0;
	TSet<int32> ActivateTrackRequests;
	TSet<int32> DeactivateTrackRequests;
};

UCLASS(hidecategories=Object, MinimalAPI, BlueprintType)
class UDynamicWindData : public UTransformProviderData
{
	GENERATED_BODY()

public:
	virtual bool IsEnabled() const override;
	virtual bool IsGpuOnly() const override { return true; }
	virtual const FGuid& GetTransformProviderID() const override;
	virtual uint32 GetUniqueAnimationCount() const override;
	virtual bool UsesSkeletonBatching() const override;
	virtual bool HasAnimationBounds() const override;
	virtual bool GetAnimationBounds(uint32 AnimationIndex, FRenderBounds& OutBounds) const override;
	virtual uint32 GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const override;
	virtual FTransformProviderRenderProxy* CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* ExtensionProxy) const override;
};

class FDynamicWindDataProxy : public FTransformProviderRenderProxy
{
	friend class UDynamicWindData;

public:
	DYNAMICWIND_API FDynamicWindDataProxy(const UDynamicWindData* BankData, FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy, const UDynamicWindSkeletalData* InSkeletalData);
	DYNAMICWIND_API virtual ~FDynamicWindDataProxy();
	DYNAMICWIND_API virtual void CreateRenderThreadResources(FSceneInterface& Scene, FRHICommandListBase& RHICmdList) override;
	DYNAMICWIND_API virtual void DestroyRenderThreadResources() override;

private:
	FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy = nullptr;
	TObjectPtr<const class UDynamicWindSkeletalData> SkeletalData = nullptr;
	class FDynamicWindTransformProvider* TransformProvider = nullptr;
	FDynamicWindRenderData* DataInstanceRenderData = nullptr;
	uint32 DataInstanceUniqueId = 0;
};

/**
 * Per-skinned-asset runtime instance of UDynamicWindData.
 *
 * One DataInstance is created per unique USkinnedAsset among registered ISKM components
 * in a world, owned by UDynamicWindSubsystem. All ISKMs sharing that asset are
 * assigned this DataInstance as their transform provider, sharing a single
 * skinning-extension batch keyed off (Asset, DataInstance) identity.
 */
UCLASS(NotBlueprintable, NotPlaceable, Transient, MinimalAPI, hidecategories = Object)
class UDynamicWindDataInstance : public UDynamicWindData
{
	GENERATED_BODY()

public:
	/** Create a DataInstance for a given skinned asset, owned by the subsystem. */
	static DYNAMICWIND_API UDynamicWindDataInstance* CreateDynamicWindDataInstance(
		UDynamicWindSubsystem* Outer,
		UDynamicWindData*      ParentData,
		USkinnedAsset*         SkinnedAsset);

	/** Allocate a track slot for an instance with the given world-space transform. */
	DYNAMICWIND_API int32 AllocateTrack(const FTransform3f& InstanceToWorld);

	/** Release a track slot by its public index. Returns true if the slot was active. */
	DYNAMICWIND_API bool DeallocateTrack(int32 PublicTrackIndex);

	/** Update the world transform for an already-allocated track. Call when the owning
	 *  component moves so per-instance force evaluation stays at the correct position.
	 *  Does NOT call SubmitChanges — caller batches that after updating all tracks. */
	DYNAMICWIND_API void UpdateTrack(int32 PublicTrackIndex, const FTransform3f& NewInstanceToWorld);

	DYNAMICWIND_API void SubmitChanges();

	USkinnedAsset* GetSkinnedAsset() const
	{
		return SkinnedAsset.Get();
	}

	USkeleton* GetSkeleton() const
	{
		return Skeleton.Get();
	}

	UDynamicWindData* GetParentProvider() const
	{
		return ParentProvider;
	}

	FDynamicWindRenderData* GetRenderDataForProxy() const
	{
		return RenderData.Get();
	}

	//~ Begin UObject Interface
	virtual void BeginDestroy() override;
	//~ End UObject Interface

	//~ Begin UTransformProviderData Interface
	virtual UTransformProviderData* GetRootTransformProvider() override;
	virtual const FGuid& GetTransformProviderID() const override;
	virtual uint32 GetUniqueAnimationCount() const override;
	virtual uint32 GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const override;
	//~ End UTransformProviderData Interface

private:
	UPROPERTY()
	TObjectPtr<UDynamicWindData> ParentProvider;

	UPROPERTY()
	TWeakObjectPtr<USkinnedAsset> SkinnedAsset;

	UPROPERTY()
	TWeakObjectPtr<USkeleton> Skeleton;

	FDynamicWindTrackPool TrackPool;
	int32 LastSubmittedTrackCount = 0;

	TUniquePtr<FDynamicWindRenderData> RenderData;

	FCriticalSection TrackPoolCS;
};
