// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/TransformProviderData.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "DynamicWindSubsystem.h"
#include "HAL/CriticalSection.h"
#include "Math/Vector.h"
#include "PrimitiveComponentId.h"
#include "RenderCommandFence.h"
#include "Shared/DynamicWindCommon.h"
#include "Templates/UniquePtr.h"

#include "DynamicWindData.generated.h"

class FInstancedSkinningSceneExtensionProxy;
class UDynamicWindSkeletalData;
class UInstancedSkinnedMeshComponent;
class USkeleton;
class USkinnedAsset;
class UDynamicWindDataInstance;

struct FDynamicWindRenderData
{
	uint32 AssetUniqueId = 0;
	uint32 NumBones = 0;
	TSet<FPrimitiveComponentId> ComponentIds;
	int32  AssetEntryIndex = INDEX_NONE;
	uint32 RefCount        = 0;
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
	DYNAMICWIND_API FDynamicWindDataProxy(const UDynamicWindData* InData, FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy, const UDynamicWindSkeletalData* InSkeletalData);

	DYNAMICWIND_API virtual ~FDynamicWindDataProxy();
	DYNAMICWIND_API virtual void CreateRenderThreadResources(FSceneInterface& Scene, FRHICommandListBase& RHICmdList) override;
	DYNAMICWIND_API virtual void DestroyRenderThreadResources() override;

private:
	FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy = nullptr;
	const UDynamicWindSkeletalData* SkeletalData = nullptr;
	class FDynamicWindTransformProvider* TransformProvider = nullptr;
	FDynamicWindRenderData* DataInstanceRenderData = nullptr;
	uint32 MaxActiveInstances = 0;
};

/**
 * Per-skinned-asset runtime instance of UDynamicWindData.
 *
 * One DataInstance is created per unique USkinnedAsset among registered ISKM components
 * in a world, owned by UDynamicWindSubsystem. All ISKMs sharing that asset are
 * assigned this DataInstance as their transform provider, sharing a single
 * skinning-extension batch keyed off the provider's unique id.
 */
UCLASS(NotBlueprintable, NotPlaceable, Transient, MinimalAPI, hidecategories = Object)
class UDynamicWindDataInstance : public UDynamicWindData
{
	GENERATED_BODY()

public:
	/** Create a DataInstance for a given skinned asset. Reads MaxActiveInstances from
	 *  the skel mesh's UDynamicWindSkeletalData AssetUserData, falling back to the
	 *  r.DynamicWind.MaxActiveInstances CVar default if unset. */
	static DYNAMICWIND_API UDynamicWindDataInstance* Create(
		UDynamicWindSubsystem* Outer,
		UDynamicWindData*      ParentData,
		USkinnedAsset*         SkinnedAsset);

	USkinnedAsset* GetSkinnedAsset() const          { return SkinnedAsset.Get(); }
	USkeleton*     GetSkeleton() const              { return Skeleton.Get(); }
	UDynamicWindData* GetParentProvider() const     { return ParentProvider; }
	FDynamicWindRenderData* GetRenderDataForProxy() const { return RenderData.Get(); }
	uint32 GetMaxActiveInstances() const            { return MaxActiveInstances; }

	virtual void BeginDestroy() override;
	virtual bool IsReadyForFinishDestroy() override;
	virtual UTransformProviderData* GetRootTransformProvider() override;

	/** Register a component primitive with this DataInstance. Enqueues a render command. */
	DYNAMICWIND_API void AddComponentId(FPrimitiveComponentId ComponentId);

	/** Unregister a component primitive. Enqueues a render command. */
	DYNAMICWIND_API void RemoveComponentId(FPrimitiveComponentId ComponentId);

	//~ Begin UTransformProviderData Interface
	virtual const FGuid& GetTransformProviderID() const override;
	virtual uint32 GetUniqueAnimationCount() const override;
	virtual uint32 GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const override;
	//~ End UTransformProviderData Interface

private:
	void InitFromAsset(UDynamicWindData* InParent, USkinnedAsset* InAsset, USkeleton* InSkeleton);

	UPROPERTY()
	TObjectPtr<UDynamicWindData> ParentProvider;

	UPROPERTY()
	TWeakObjectPtr<USkinnedAsset> SkinnedAsset;

	UPROPERTY()
	TWeakObjectPtr<USkeleton> Skeleton;

	TUniquePtr<FDynamicWindRenderData> RenderData;

	/** Blocks UObject finalization until the render-thread release command has completed,
	 *  so GC doesn't reclaim this object while the render proxy still holds references. */
	FRenderCommandFence DestroyFence;

	uint32 MaxActiveInstances = 0;

};

