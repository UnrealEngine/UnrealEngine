// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Inputs/WaterInputRegistration.h"
#include "Math/Box.h"
#include "Stats/Stats.h"
#include "Templates/UniquePtr.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "WaterInputsSubsystem.generated.h"

class FWaterInputProxy;
class UWaterInputComponent;
struct FResourceSizeEx;

DECLARE_MULTICAST_DELEGATE_TwoParams(FWaterInputZonesChanged, bool /* bReassign */, const FSoftObjectPath& /* DeletedZone */);

/** Owns registered input objects on the game thread and tracks readiness independently of rendering, and publishes dirty render proxies. */
UCLASS(MinimalAPI)
class UWaterInputsSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	/** Shared Details-panel condition for properties used only by the water atlas. */
	UFUNCTION()
	static bool IsWaterAtlasEnabled();
#endif

	// Begin UObject interface
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	// End UObject interface

	// Begin USubsystem interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// End USubsystem interface

	// Begin FTickableGameObject interface
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UWaterInputsSubsystem, STATGROUP_Tickables); }
	virtual bool IsTickableInEditor() const override { return true; }
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual void Tick(float DeltaTime) override;
	// End FTickableGameObject interface

	/** Game thread. Retain the token while registered; replacing it cannot release a newer registration of the same object. */
	[[nodiscard]] WATER_API FWaterInputHandle RegisterWaterInput(const UObject* InInput);

	/** Clear membership and queue removal of published proxies. Outstanding handles become stale. Game thread only. */
	WATER_API void UnregisterAllWaterInputs();

	/** Mark all registered inputs for proxy recreation on the next enabled publication update. Game thread only. */
	void DirtyRenderState() { check(IsInGameThread()); bAllInputsDirty = true; }

	/** Mark a registered input for proxy recreation; unregistered objects are ignored. Game thread only. */
	WATER_API void DirtyRenderState(const UObject* Input);

	/** Availability only dirties publication; authored zone edits also request assignment updates after the edit completes. */
	void NotifyWaterZoneChanged(bool bReassign, const FSoftObjectPath& DeletedZone = {});
	FWaterInputZonesChanged OnWaterZonesChanged;

	/** Delay ownership updates until actor registration or the current authoring edit has finished. */
	void RequestZoneAssignment(UWaterInputComponent* Input, bool bReassign);
	void FlushPendingZoneAssignment(UWaterInputComponent* Input);

	/** Publish dirty proxies when enabled, otherwise remove published proxies. The caller supplies feature enablement and schedules this update. Game thread only. */
	void UpdateRenderState(bool bEnabled);

	/** Inputs last observed as ready. Borrow on the game thread until membership changes; recheck readiness before creating proxies. */
	TConstArrayView<TObjectPtr<const UObject>> GetInputs() const { check(IsInGameThread()); return Inputs; }

private:
	friend class FWaterGameThreadInputRegistrationTest;
	friend class FWaterInputZoneSelectionTest;
	friend class FWaterInputZonePersistenceTest;

	/** Validate the assigned zone against this world's current registration and actor identity. */
	int32 ResolveInputZoneIndex(const UObject* InputObject) const;

	/** Creates and assigns displacement inputs; other stages retain their own routing contract. */
	TUniquePtr<FWaterInputProxy> CreateInputProxy(const UObject* InputObject) const;

	/** Remove the input only if the supplied registration is still current. */
	void UnregisterWaterInput(FObjectKey InputKey, uint64 RegistrationId);

	/** Transfer a proxy to the render thread, or queue removal for null. Unpublished IDs need no removal command. */
	void QueueInputProxyUpdate(uint64 RegistrationId, TUniquePtr<FWaterInputProxy> Proxy);

	TMap<TWeakObjectPtr<UWaterInputComponent>, bool> PendingZoneAssignments;

	/** Current registration ID for each input, used to reject stale handles. */
	TMap<FObjectKey, uint64> RegistrationIds;

	/** Never reset when clearing membership, so outstanding handles cannot alias later registrations. */
	uint64 NextRegistrationId = 1;

	/** True between initialization and deinitialization. */
	bool bAcceptingRegistrations = false;

	/** Registered inputs that have reported ready. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<const UObject>> Inputs;

	/** Registered inputs waiting to become ready, checked each tick. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<const UObject>> NotReadyInputs;
	/** Registered objects awaiting proxy recreation; keys do not add GC ownership. */
	TSet<FObjectKey> DirtyInputs;

	/** IDs with queued proxy publication that require matching removal. */
	TSet<uint64> PublishedInputIds;

	/** Recreate every registered input on the next enabled update. */
	bool bAllInputsDirty = true;

	/** Last processed enable state; re-enabling republishes all registrations. */
	bool bRenderProxiesEnabled = false;
};
