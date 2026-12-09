// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "WaterBodyComponent.h"
#include "WaterBodyInterface.h"
#include "WaterZoneActor.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakInterfacePtr.h"

#define UE_API WATER_API

class FWaterViewExtension;

DECLARE_MULTICAST_DELEGATE_OneParam(FWaterBodyEvent, IWaterBodyInterface*);
#if WITH_EDITOR
DECLARE_MULTICAST_DELEGATE_TwoParams(FWaterBodyChangedEvent, IWaterBodyInterface*, const FOnWaterBodyChangedParams&);
#endif // WITH_EDITOR


class FWaterBodyManager
{
public:
	UE_API void Initialize(UWorld* World);
	UE_API void Deinitialize();

	/** 
	 * Register any water body component upon addition to the world
	 * @param InWaterBodyComponent
	 * @return int32 the unique sequential index assigned to this water body component
	 */
	UE_API int32 AddWaterBodyComponent(UWaterBodyComponent* InWaterBodyComponent);

	/** Unregister any water body upon removal to the world */
	UE_API void RemoveWaterBodyComponent(UWaterBodyComponent* InWaterBodyComponent);

	/** Register a water body interface upon addition to the world and return its unique sequential index. */
	UE_API int32 AddWaterBody(IWaterBodyInterface* InWaterBody);

	/** Unregister a water body interface upon removal from the world. */
	UE_API void RemoveWaterBody(IWaterBodyInterface* InWaterBody);

	/** Register a water zone interface upon addition to the world and return its unique sequential index. */
	UE_API int32 AddWaterZone(IWaterZoneInterface* InWaterZone);

	/** Unregister a water zone interface upon removal from the world. */
	UE_API void RemoveWaterZone(IWaterZoneInterface* InWaterZone);

	/** Recomputes water gpu data whenever it changes on one of the managed water types. */
	UE_API void RequestGPUDataRebuild();

	/** Recomputes wave-related data whenever it changes on one of water bodies. */
	UE_API void RequestWaveDataRebuild();

	/** Returns the maximum of all MaxWaveHeight : */
	float GetGlobalMaxWaveHeight() const { return GlobalMaxWaveHeight; }

	/** Execute a predicate function on each valid water body. Predicate should return false for early exit. */
	UE_API void ForEachWaterBody(TFunctionRef<bool(IWaterBodyInterface*)> Pred, bool bOnlyActiveLevelCollection = false) const;

	/** Execute a predicate function on each valid water body. Predicate should return false for early exit. */
	static UE_API void ForEachWaterBody(const UWorld* World, TFunctionRef<bool(IWaterBodyInterface*)> Pred, bool bOnlyActiveLevelCollection = false);

	/** Execute a predicate function on each valid UWaterBodyComponent. Predicate should return false for early exit. */
	UE_API void ForEachWaterBodyComponent (TFunctionRef<bool(UWaterBodyComponent*)> Pred) const;

	/** Execute a predicate function on each valid UWaterBodyComponent. Predicate should return false for early exit. */
	static UE_API void ForEachWaterBodyComponent (const UWorld* World, TFunctionRef<bool(UWaterBodyComponent*)> Pred);

	/** Execute a predicate function on each valid water zone. Predicate should return false for early exit. */
	UE_API void ForEachWaterZone(TFunctionRef<bool(IWaterZoneInterface*)> Pred) const;

	/** Execute a predicate function on each valid water zone. Predicate should return false for early exit. */
	static UE_API void ForEachWaterZone(const UWorld* World, TFunctionRef<bool(IWaterZoneInterface*)> Pred);

	bool HasAnyWaterBodies() const { return WaterBodies.Num() > 0; }

	int32 NumWaterBodies() const { return WaterBodies.Num(); }
	int32 MaxWaterBodyIndex() const { return WaterBodies.GetMaxIndex(); }

	/** Shrinks the sparse array storage for water bodies and water zones. Ensures that MaxIndex == MaxAllocatedIndex */
	UE_API void Shrink();

	int32 NumWaterZones() const { return WaterZones.Num(); }
	AWaterZone* GetWaterZone(int32 Index) const { return WaterZones.IsValidIndex(Index) ? Cast<AWaterZone>(WaterZones[Index].Get()) : nullptr; }

	FWaterViewExtension* GetWaterViewExtension() { return WaterViewExtension.Get(); }

	TWeakPtr<FWaterViewExtension, ESPMode::ThreadSafe> GetWaterViewExtensionWeakPtr() { return WaterViewExtension; }

	FWaterBodyEvent OnWaterBodyAdded;

	FWaterBodyEvent OnWaterBodyRemoved;

#if WITH_EDITOR
	/** Broadcast when a managed water body changes in the editor. */
	FWaterBodyChangedEvent OnWaterBodyChanged;
#endif // WITH_EDITOR

private:
	/** List of water bodies registered to this manager. */
	TSparseArray<TWeakInterfacePtr<IWaterBodyInterface>> WaterBodies;

	/** List of Water zones registered to this manager. */
	TSparseArray<TWeakInterfacePtr<IWaterZoneInterface>> WaterZones;

	float GlobalMaxWaveHeight = 0.0f;

	TSharedPtr<FWaterViewExtension, ESPMode::ThreadSafe> WaterViewExtension;
};

#undef UE_API
