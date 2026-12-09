// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SkinnedMeshComponent.h"
#include "PCGManagedResource.h"
#include "PCGManagedComponent.h"

#include "MeshSelectors/PCGSkinnedMeshDescriptor.h"

#include "InstanceDataSceneProxy.h"
#include "Algo/Compare.h"
#include "UObject/ObjectMacros.h"

#if WITH_EDITOR
#include "Containers/Ticker.h"
#endif

#include "PCGProceduralISKMComponent.generated.h"

class FPrimitiveSceneProxy;
class FStreamingTextureLevelContext;
class IPCGGraphExecutionSource;
class UTransformProviderData;
struct FInstancedSkinnedMeshSceneProxyDesc;
struct FPCGContext;
struct FPrimitiveMaterialInfo;
struct FStreamingRenderAssetPrimitiveInfo;

#if WITH_EDITOR
struct FPropertyChangedEvent;
#endif

/** Instanced skinned primitive whose instance data lives only in the GPU scene. */
UCLASS(ClassGroup = Rendering, MinimalAPI, hideCategories = (Collision, Cooking, HLOD, MeshPainting, Navigation, Physics, RayTracing))
class UPCGProceduralISKMComponent : public USkinnedMeshComponent
{
	GENERATED_UCLASS_BODY()

public:
	//~ Begin UActorComponent Interface
#if WITH_EDITOR
	PCG_API virtual void OnRegister() override;
	PCG_API virtual void OnUnregister() override;
#endif
	virtual bool ShouldCreatePhysicsState() const override { return false; }
	virtual bool IsHLODRelevant() const override { return false; }
	//~ End UActorComponent Interface

	//~ Begin UPrimitiveComponent Interface
	PCG_API virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	PCG_API virtual FMatrix GetRenderMatrix() const override;
	PCG_API virtual FBoxSphereBounds CalcBounds(const FTransform& BoundTransform) const override;
	virtual bool SupportsStaticLighting() const override { return false; }
#if WITH_EDITOR
	PCG_API virtual FBox GetStreamingBounds() const override;
#endif
	PCG_API virtual void GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override;
	//~ End UPrimitiveComponent Interface

	//~ Begin INavRelevantInterface Interface
	virtual bool IsNavigationRelevant() const override { return false; }
	//~ End INavRelevantInterface Interface

	//~ Begin USkinnedMeshComponent Interface
	virtual void RefreshBoneTransforms(FActorComponentTickFunction* TickFunction = nullptr) override { /* Bone transforms come from the GPU. */ }
	PCG_API virtual bool GetMaterialStreamingData(int32 MaterialIndex, FPrimitiveMaterialInfo& MaterialData) const override;
	//~ End USkinnedMeshComponent Interface

	void InitFromDescriptor(const FPCGSoftSkinnedMeshComponentDescriptor& InDescriptor);

	int32 GetNumInstances() const { return NumInstances; }
	PCG_API void SetNumInstances(int32 InNumInstances);

	int32 GetNumCustomDataFloats() const { return NumCustomDataFloats; }
	PCG_API void SetNumCustomDataFloats(int32 InNumCustomDataFloats);

	/** World bounds covering all instances. */
	void GetBounds(FBox& OutWorldBounds) const { OutWorldBounds = WorldBounds; }
	PCG_API void SetBounds(const FBox& InWorldBounds);

	PCG_API void SetCullDistances(int32 InStartCullDistance, int32 InEndCullDistance);
	void GetCullDistances(int32& OutStartCullDistance, int32& OutEndCullDistance) const
	{
		OutStartCullDistance = InstanceStartCullDistance;
		OutEndCullDistance = InstanceEndCullDistance;
	}

	PCG_API void SetMinDrawDistance(int32 InMinDrawDistance);

	/** Spatial hashes provide bounds for sub-ranges of instances within this primitive, enabling early CPU culling. */
	PCG_API void SetSpatialHashes(TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>&& InSpatialHashes);

	UTransformProviderData* GetTransformProvider() const { return TransformProvider; }
	PCG_API void SetTransformProvider(UTransformProviderData* InTransformProvider);

	/** Builds the descriptor backing both the mesh object and the scene proxy, including the GPU-only instance data proxy. */
	PCG_API void GetSceneProxyDesc(FInstancedSkinnedMeshSceneProxyDesc& OutSceneProxyDesc) const;

protected:
#if WITH_EDITOR
	//~ Begin UObject Interface
	PCG_API virtual void PostEditUndo() override;
	//~ End UObject Interface
#endif

	/** Disables features that cannot work without CPU instance transforms. */
	PCG_API virtual void ValidateComponentSetup();

private:
#if WITH_EDITOR
	/** Executed when the render state of any actor component is dirtied. */
	void OnRenderStateDirty(UActorComponent& InComponent);

	void OnTransformProviderPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent);
	bool TickTransformProviderRefresh(float InDeltaTime);

	FTSTicker::FDelegateHandle TransformProviderRefreshHandle;

	bool bIsSelfDirtying = false;
#endif

protected:
	UPROPERTY(EditAnywhere, Category = Instances)
	int32 NumInstances = 0;

	/** Number of floats available per instance for custom data. */
	UPROPERTY(EditAnywhere, Category = Instances)
	int32 NumCustomDataFloats = 0;

	static inline const float DefaultBoundsExtent = 500.0f;

	UPROPERTY(EditAnywhere, Category = Instances)
	FBox WorldBounds = FBox(-FVector::OneVector * DefaultBoundsExtent, FVector::OneVector * DefaultBoundsExtent);

	/** Resolves each instance's animation index into a bone transform range. Null renders every instance in ref pose. */
	UPROPERTY(Transient)
	TObjectPtr<UTransformProviderData> TransformProvider;

	/** Distance from camera at which each instance begins to draw. */
	UPROPERTY(EditAnywhere, Category = Culling)
	int32 InstanceMinDrawDistance = 0;

	/** Distance from camera at which each instance begins to fade out. */
	UPROPERTY(EditAnywhere, Category = Culling)
	int32 InstanceStartCullDistance = 0;

	/** Distance from camera at which each instance completely fades out. */
	UPROPERTY(EditAnywhere, Category = Culling)
	int32 InstanceEndCullDistance = 0;

	TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem> SpatialHashes;
};

struct FPCGProceduralISKMCBuilderParameters
{
	friend inline uint32 GetTypeHash(const FPCGProceduralISKMCBuilderParameters& Key)
	{
		uint32 Hash = GetTypeHash(Key.Descriptor);
		Hash = GetArrayHash(Key.CustomPrimitiveData.GetData(), Key.CustomPrimitiveData.Num(), Hash);
		return Hash;
	}

	inline bool operator==(const FPCGProceduralISKMCBuilderParameters& Other) const
	{
		return Descriptor == Other.Descriptor
			&& Algo::Compare(CustomPrimitiveData, Other.CustomPrimitiveData);
	}

	FPCGSoftSkinnedMeshComponentDescriptor Descriptor;
	TConstArrayView<float> CustomPrimitiveData;
};

UCLASS(MinimalAPI, BlueprintType)
class UPCGManagedProceduralISKMComponent : public UPCGManagedComponent
{
	GENERATED_BODY()

public:
	//~ Begin UObject interface
	PCG_API virtual void PostLoad() override;
	//~ End UObject interface

	//~ Begin UPCGManagedResource interface
	PCG_API virtual bool ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;
	//~ End UPCGManagedResource interface

	//~ Begin UPCGManagedComponent interface
	PCG_API virtual void ResetComponent() override;
	virtual bool SupportsComponentReset() const override { return true; }
	PCG_API virtual void MarkAsUsed() override;
	PCG_API virtual void MarkAsReused() override;
	//~ End UPCGManagedComponent interface

	PCG_API UPCGProceduralISKMComponent* GetComponent() const;
	PCG_API void SetComponent(UPCGProceduralISKMComponent* InComponent);

	PCG_API void SetDescriptor(const FPCGSoftSkinnedMeshComponentDescriptor& InDescriptor);
	PCG_API void SetDescriptor(FPCGSoftSkinnedMeshComponentDescriptor&& InDescriptor);

	const FPCGSoftSkinnedMeshComponentDescriptor& GetDescriptor() const { return Descriptor; }

	PCG_API void SetRootLocation(const FVector& InRootLocation);

	uint64 GetSettingsUID() const { return SettingsUID; }
	void SetSettingsUID(uint64 InSettingsUID) { SettingsUID = InSettingsUID; }

protected:
	UPROPERTY()
	FPCGSoftSkinnedMeshComponentDescriptor Descriptor;

	UPROPERTY()
	bool bHasRootLocation = false;

	UPROPERTY()
	FVector RootLocation = FVector::ZeroVector;

	UPROPERTY(Transient)
	uint64 SettingsUID = -1; // purposefully a value that will never happen in data
};

namespace PCGManagedProceduralISKMComponent
{
	/** Reuses or creates the managed component on the target actor, registered as a resource of the execution source. Returns null when the source has no managed resource container. */
	UPCGManagedProceduralISKMComponent* GetOrCreateManagedProceduralISKMC(AActor* InTargetActor, IPCGGraphExecutionSource* InExecutionSource, uint64 InSettingsUID, FPCGProceduralISKMCBuilderParameters&& InParams, FPCGContext* OptionalContext = nullptr);
}
