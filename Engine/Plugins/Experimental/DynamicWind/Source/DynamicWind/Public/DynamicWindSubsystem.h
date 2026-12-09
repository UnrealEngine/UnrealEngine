// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SparseArray.h"
#include "DynamicWindLog.h"
#include "DynamicWindParameters.h"
#include "PrimitiveComponentId.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtr.h"

#include "DynamicWindSubsystem.generated.h"

class FDynamicWindTransformProvider;
class UDynamicWindData;
class UDynamicWindGridSimulation;
class UInstancedSkinnedMeshComponent;
class USkeleton;
class USkinnedAsset;
class UTextureRenderTargetVolume;
class UTransformProviderData;

UCLASS(BlueprintType, ClassGroup = (Rendering, Common))
class UDynamicWindSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	DYNAMICWIND_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	DYNAMICWIND_API virtual void PostInitialize() override;
	DYNAMICWIND_API virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	DYNAMICWIND_API virtual void PreDeinitialize() override;

	DYNAMICWIND_API virtual void Tick(float DeltaTime) override;
	DYNAMICWIND_API virtual bool IsTickable() const override;
	DYNAMICWIND_API virtual bool IsTickableInEditor() const override;
	DYNAMICWIND_API virtual TStatId GetStatId() const override;

	/** True when the Dynamic Wind settings opt in to the grid. */
	static DYNAMICWIND_API bool IsGridSimulationEnabled();

	/**
	 * The player-following wind grid if it exists and is currently enabled, otherwise null.
	 */
	DYNAMICWIND_API UDynamicWindGridSimulation* GetActiveGridSimulation() const;

	static DYNAMICWIND_API bool IsEnabled();

	/** Returns the current value of r.DynamicWind.Force.Enable. */
	static DYNAMICWIND_API bool IsForceSimulationEnabled();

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

	/** Appends a temporal event to an existing force. No-op if the handle is stale. */
	DYNAMICWIND_API void EmitTemporalEvent(
		FDynamicWindForceHandle Handle,
		const FDynamicWindTemporalEventParameters& Event);

	/** Release an existing force. No-op if the handle is stale. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|Force")
	DYNAMICWIND_API void ReleaseForce(FDynamicWindForceHandle Handle);

	/** Defers release briefly so editor component re-registration can preserve the force history. */
	DYNAMICWIND_API void QueueForceRelease(FDynamicWindForceHandle Handle);

	/** Cancels a queued release if the generation-safe handle is still alive. */
	DYNAMICWIND_API bool CancelForceRelease(FDynamicWindForceHandle Handle);

	/** Register a push capsule. Returns a generation-safe handle. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|PushCapsule")
	DYNAMICWIND_API FDynamicWindPushCapsuleHandle RegisterPushCapsule(const FDynamicWindPushCapsuleParameters& Params);

	/** Update an existing push capsule. No-op if the handle is stale. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|PushCapsule")
	DYNAMICWIND_API void UpdatePushCapsule(FDynamicWindPushCapsuleHandle Handle, const FDynamicWindPushCapsuleParameters& Params);

	/** Release a push capsule. No-op if the handle is stale. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|PushCapsule")
	DYNAMICWIND_API void ReleasePushCapsule(FDynamicWindPushCapsuleHandle Handle);

	/**
	 * Register an external velocity volume for promotion and integration. Each call takes its own slot, so
	 * registering one texture twice samples it twice. The registration is dropped automatically once Owner is
	 * destroyed; pass null to keep it alive until released by handle.
	 */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|ExternalVolume", meta=(DefaultToSelf="Owner"))
	DYNAMICWIND_API FDynamicWindSimulationVolumeHandle RegisterExternalVolume(
		const FDynamicWindSimulationVolumeParameters& Params, const UObject* Owner);

	/** Update an external velocity volume. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|ExternalVolume")
	DYNAMICWIND_API void UpdateExternalVolume(FDynamicWindSimulationVolumeHandle Handle, const FDynamicWindSimulationVolumeParameters& Params);

	/** Release an external velocity volume. */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|ExternalVolume")
	DYNAMICWIND_API void ReleaseExternalVolume(FDynamicWindSimulationVolumeHandle Handle);

	/**
	 * Contribute a velocity to the player-following wind grid for one frame, via NDC. 
	 *
	 * Lifetime belongs to whoever writes the channel: a Niagara emitter contributes for as long as its
	 * particles live, whereas a caller here must call every frame to sustain a source.
	 *
	 * @param Position  World-space centre, cm.
	 * @param Velocity  Velocity to contribute, cm/s.
	 * @param Radius    Falloff radius, cm.
	 */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|Grid")
	DYNAMICWIND_API void InjectSingleFrameWindVelocity(FVector Position, FVector Velocity, float Divergence, float Radius);

	/**
	 * The player-following grid's velocity field, cm/s, with the transforms mapping its texture space [0, 1]
	 * to world and back. False until the grid publishes a transform, and again once it goes inactive.
	 *
	 * One call because the two are only meaningful together: the grid re-snaps its origin as the player
	 * moves, so a cached transform places a later texture wrongly.
	 */
	UFUNCTION(BlueprintCallable, Category = "DynamicWind|Grid")
	DYNAMICWIND_API bool TryGetGridSimulationVelocityTexture(
		UTextureRenderTargetVolume*& OutVelocityTexture, FTransform& OutUVToWorld, FTransform& OutWorldToUV) const;

	/**
	 * Tears the grid down and drops this subsystem's reference to it. Ignores the enable setting, since a
	 * grid built while it was on still holds resources.
	 *
	 */
	DYNAMICWIND_API void ShutdownGridSimulation();

private:
	void CreateTransformProvider(UWorld& World);
	void ReleaseTransformProvider();

	/** Owns the wind field, the player tracking, and the one external volume the grid registers. */
	UPROPERTY(Transient)
	TObjectPtr<UDynamicWindGridSimulation> GridSimulation;

	void OnComponentRegistered(UInstancedSkinnedMeshComponent* Component);
	void OnComponentUnregistered(UInstancedSkinnedMeshComponent* Component);
	void OnComponentSetTransformProvider(UInstancedSkinnedMeshComponent* Component, UTransformProviderData* NewProvider);

	bool RemoveForce(FDynamicWindForceHandle Handle);
	void PushForcesToProvider();
	void PushCapsulesToProvider();
	void PushExternalVolumesToProvider();
	void PushComponentIdsToProvider();
	void PushWindParametersToProvider();

	void SendAddComponentId(uint32 AssetUniqueId, FPrimitiveComponentId ComponentId);
	void SendRemoveComponentId(uint32 AssetUniqueId, FPrimitiveComponentId ComponentId);

	using FTransformProviderPtr = TSharedPtr<FDynamicWindTransformProvider, ESPMode::ThreadSafe>;

	FTransformProviderPtr TransformProvider;

	UPROPERTY(Transient)
	FDynamicWindParameters WindParameters;

	bool bHasWindParameters = false;

	/** Per-component memory of which asset id it was registered against, so we can
	 *  unregister cleanly after the component's transform provider or skinned asset has
	 *  already changed. Game-thread only. */
	TMap<TWeakObjectPtr<UInstancedSkinnedMeshComponent>, uint32> ComponentToAssetId;

	template <typename TParameters>
	struct TCoverageSlot
	{
		TParameters Data;
		uint32 Generation = 0;
	};

	struct FForceSlot
	{
		FDynamicWindForceParameters Data;
		uint32 Generation = 0;
	};

	TSparseArray<FForceSlot> Forces;
	TMap<FDynamicWindForceHandle, double> PendingForceReleases;
	TSparseArray<TCoverageSlot<FDynamicWindPushCapsuleParameters>> PushCapsules;

	using FPushCapsuleSlot = TCoverageSlot<FDynamicWindPushCapsuleParameters>;

	struct FExternalVolumeSlot
	{
		FDynamicWindSimulationVolumeParameters Data;
		FMatrix44f VolumeUVToWorld = FMatrix44f::Identity;
		FMatrix44f WorldToVolumeUV = FMatrix44f::Identity;
		uint32 Generation = 0;

		/**
		 * Scopes the registration to a holder's lifetime. Explicitly null means the slot is released only by
		 * an explicit handle call; otherwise the slot is dropped once the holder is gone.
		 */
		TWeakObjectPtr<const UObject> Owner;
	};

	TSparseArray<FExternalVolumeSlot> ExternalVolumes;

	uint32 NextSlotGeneration = 1;

	/** Drops slots whose owner has been destroyed. */
	void SweepStaleExternalVolumes();

	/** Assigns a slot's parameters, resolving its transforms and updating what keeps its texture alive. */
	void SetExternalVolumeSlotData(FExternalVolumeSlot& Slot, const FDynamicWindSimulationVolumeParameters& Params);
	void ReleaseExternalVolumeSlotData(FExternalVolumeSlot& Slot);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextureRenderTargetVolume>> ReferencedVolumeTextures;

	FDelegateHandle OnPostGarbageCollectHandle;
	FDelegateHandle OnRegisteredHandle;
	FDelegateHandle OnUnregisteredHandle;
	FDelegateHandle OnTransformProviderChangedHandle;
	FDelegateHandle OnPreRecreateScene;
	FDelegateHandle OnPostRecreateScene;
};
