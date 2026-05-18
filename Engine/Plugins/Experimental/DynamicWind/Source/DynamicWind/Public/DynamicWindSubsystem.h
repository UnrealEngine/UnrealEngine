// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SparseArray.h"
#include "Containers/Ticker.h"
#include "DynamicWindLog.h"
#include "DynamicWindParameters.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/PimplPtr.h"
#include "Components/SceneComponent.h"
#include "UObject/WeakObjectPtr.h"

#include "DynamicWindSubsystem.generated.h"

class FDynamicWindTransformProvider;
class UDynamicWindData;
class UDynamicWindDataInstance;
class UInstancedSkinnedMeshComponent;
class USkeleton;
class USkinnedAsset;
class UTransformProviderData;

enum class ECoverageSourceKind : uint8
{
	Force,
	PushCapsule,
};

struct FCoverageSourceId
{
	ECoverageSourceKind Kind  = ECoverageSourceKind::Force;
	int32               Index = INDEX_NONE;

	bool operator==(const FCoverageSourceId& Other) const
	{
		return Kind == Other.Kind && Index == Other.Index;
	}

	friend uint32 GetTypeHash(const FCoverageSourceId& Id)
	{
		return HashCombine(::GetTypeHash(static_cast<uint8>(Id.Kind)), ::GetTypeHash(Id.Index));
	}
};

UCLASS(BlueprintType, ClassGroup = (Rendering, Common))
class UDynamicWindSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	struct FComponentState;
	struct FComponentOctree;

	DYNAMICWIND_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	DYNAMICWIND_API virtual void PostInitialize() override;
	DYNAMICWIND_API virtual void PreDeinitialize() override;

	static DYNAMICWIND_API bool IsEnabled();

	UFUNCTION(BlueprintCallable, Category = "DynamicWind")
	DYNAMICWIND_API float GetBlendedWindAmplitude() const;

	UFUNCTION(BlueprintCallable, Category = "DynamicWind")
	DYNAMICWIND_API void UpdateWindParameters(const FDynamicWindParameters& Parameters);

	/** Register a radial wind force. Returns a generation-safe handle. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|Force")
	DYNAMICWIND_API FDynamicWindForceHandle RegisterForce(const FDynamicWindForceParameters& Params);

	/** Update an existing force. No-op if the handle is stale. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|Force")
	DYNAMICWIND_API void UpdateForce(FDynamicWindForceHandle Handle, const FDynamicWindForceParameters& Params);

	/** Release an existing force. No-op if the handle is stale. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|Force")
	DYNAMICWIND_API void ReleaseForce(FDynamicWindForceHandle Handle);

	/** Register a push capsule. Returns a generation-safe handle. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|PushCapsule")
	DYNAMICWIND_API FDynamicWindPushCapsuleHandle RegisterPushCapsule(const FDynamicWindPushCapsuleParameters& Params);

	/** Update an existing push capsule. No-op if the handle is stale. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|PushCapsule")
	DYNAMICWIND_API void UpdatePushCapsule(FDynamicWindPushCapsuleHandle Handle, const FDynamicWindPushCapsuleParameters& Params);

	/** Release a push capsule. No-op if the handle is stale. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|PushCapsule")
	DYNAMICWIND_API void ReleasePushCapsule(FDynamicWindPushCapsuleHandle Handle);

private:
	template <typename TParameters>
	struct TCoverageSourceTraits;
	struct FCoverageOps;

	void CreateTransformProvider(UWorld& World);
	void ReleaseTransformProvider();

	void OnComponentRegistered(UInstancedSkinnedMeshComponent* Component);
	void OnComponentUnregistered(UInstancedSkinnedMeshComponent* Component);
	void OnComponentSetTransformProvider(UInstancedSkinnedMeshComponent* Component, UTransformProviderData* NewProvider);
	void OnComponentTransformChanged(UInstancedSkinnedMeshComponent* Component);
	void OnComponentTransformUpdated(USceneComponent* UpdatedComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport);

	UDynamicWindDataInstance* GetOrCreateDataInstance(UDynamicWindData* ParentData, USkinnedAsset* SkinnedAsset);
	void ReleaseDataInstanceIfEmpty(UDynamicWindDataInstance* DataInstance);

	FComponentState& EnsureComponentState(UInstancedSkinnedMeshComponent* Component);
	FComponentState* FindComponentState(UInstancedSkinnedMeshComponent* Component);

	bool IsOverlapping(FCoverageSourceId Source, UInstancedSkinnedMeshComponent* Component) const;

	void GatherComponentsOverlappingSphere(const FVector& Origin, float Radius,
	                                       TArray<UInstancedSkinnedMeshComponent*>& OutComponents) const;

	void GatherComponentsOverlappingCapsule(const FVector& A, const FVector& B, float Radius,
	                                        TArray<UInstancedSkinnedMeshComponent*>& OutComponents) const;

	void EnsureInstanceOctreeBuilt(UInstancedSkinnedMeshComponent* Component, FComponentState& State);

	void PushForcesToProvider();
	void PushCapsulesToProvider();

	bool TickTrackDecay(float DeltaTime);

	using FTransformProviderPtr = TSharedPtr<FDynamicWindTransformProvider, ESPMode::ThreadSafe>;

	FTransformProviderPtr TransformProvider;

	/** Per-skinned-asset DataInstance shared across all registered ISKMs of that asset. */
	UPROPERTY()
	TMap<TWeakObjectPtr<USkinnedAsset>, TObjectPtr<UDynamicWindDataInstance>> AssetToDataInstance;

	/** Reverse lookup: components currently driven by each DataInstance. Drives lifetime. */
	TMap<TObjectPtr<UDynamicWindDataInstance>, TSet<TWeakObjectPtr<UInstancedSkinnedMeshComponent>>> DataInstanceToComponents;

	/** Per-component subsystem state (spatial coverage, force tracking, instance octree). */
	TMap<TWeakObjectPtr<UInstancedSkinnedMeshComponent>, TPimplPtr<FComponentState>> Components;

	/** Scene-wide spatial index of registered ISKMs. Created lazily on first force/capsule
	 *  registration so scenes with only global wind pay zero spatial-tracking overhead. */
	TPimplPtr<FComponentOctree> ComponentOctreePtr;

	/** Build the component octree if it doesn't exist yet, backfilling all currently-registered
	 *  components. No-op if already created. Called from RegisterForce / RegisterPushCapsule. */
	void EnsureComponentOctree();

	template <typename TParameters>
	struct TCoverageSlot
	{
		TParameters Data;
		uint32      Generation = 1;
		TSet<TWeakObjectPtr<UInstancedSkinnedMeshComponent>> CoveredComponents;
	};

	TSparseArray<TCoverageSlot<FDynamicWindForceParameters>>       Forces;
	TSparseArray<TCoverageSlot<FDynamicWindPushCapsuleParameters>> PushCapsules;

	using FForceSlot       = TCoverageSlot<FDynamicWindForceParameters>;
	using FPushCapsuleSlot = TCoverageSlot<FDynamicWindPushCapsuleParameters>;

	FDelegateHandle OnRegisteredHandle;
	FDelegateHandle OnUnregisteredHandle;
	FDelegateHandle OnTransformProviderChangedHandle;
	FTSTicker::FDelegateHandle TrackDecayTickerHandle;

#if WITH_EDITORONLY_DATA
	FDelegateHandle OnPreRecreateScene;
	FDelegateHandle OnPostRecreateScene;
#endif
};
