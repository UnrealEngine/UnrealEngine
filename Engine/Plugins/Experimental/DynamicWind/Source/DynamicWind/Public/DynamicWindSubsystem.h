// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SparseArray.h"
#include "DynamicWindLog.h"
#include "DynamicWindParameters.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtr.h"

#include "DynamicWindSubsystem.generated.h"

class FDynamicWindTransformProvider;
class UDynamicWindData;
class UDynamicWindDataInstance;
class UInstancedSkinnedMeshComponent;
class USkeleton;
class USkinnedAsset;
class UTransformProviderData;

UCLASS(BlueprintType, ClassGroup = (Rendering, Common))
class UDynamicWindSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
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
	void CreateTransformProvider(UWorld& World);
	void ReleaseTransformProvider();

	void OnComponentRegistered(UInstancedSkinnedMeshComponent* Component);
	void OnComponentUnregistered(UInstancedSkinnedMeshComponent* Component);
	void OnComponentSetTransformProvider(UInstancedSkinnedMeshComponent* Component, UTransformProviderData* NewProvider);

	UDynamicWindDataInstance* GetOrCreateDataInstance(UDynamicWindData* ParentData, USkinnedAsset* SkinnedAsset);
	void ReleaseDataInstanceIfEmpty(UDynamicWindDataInstance* DataInstance);

	void PushForcesToProvider();
	void PushCapsulesToProvider();

	using FTransformProviderPtr = TSharedPtr<FDynamicWindTransformProvider, ESPMode::ThreadSafe>;

	FTransformProviderPtr TransformProvider;

	/** Per-skinned-asset DataInstance shared across all ISKMs of that asset. */
	UPROPERTY()
	TMap<TWeakObjectPtr<USkinnedAsset>, TObjectPtr<UDynamicWindDataInstance>> AssetToDataInstance;

	/** Reverse lookup: components currently driven by each DataInstance. Drives lifetime. */
	TMap<TObjectPtr<UDynamicWindDataInstance>, TSet<TWeakObjectPtr<UInstancedSkinnedMeshComponent>>> DataInstanceToComponents;

	template <typename TParameters>
	struct TCoverageSlot
	{
		TParameters Data;
		uint32      Generation = 1;
	};

	TSparseArray<TCoverageSlot<FDynamicWindForceParameters>>       Forces;
	TSparseArray<TCoverageSlot<FDynamicWindPushCapsuleParameters>> PushCapsules;

	using FForceSlot       = TCoverageSlot<FDynamicWindForceParameters>;
	using FPushCapsuleSlot = TCoverageSlot<FDynamicWindPushCapsuleParameters>;

	FDelegateHandle OnRegisteredHandle;
	FDelegateHandle OnUnregisteredHandle;
	FDelegateHandle OnTransformProviderChangedHandle;

#if WITH_EDITORONLY_DATA
	FDelegateHandle OnPreRecreateScene;
	FDelegateHandle OnPostRecreateScene;
#endif
};
