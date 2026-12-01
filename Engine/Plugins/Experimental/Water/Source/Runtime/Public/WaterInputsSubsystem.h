// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Inputs/WaterInputRegistration.h"
#include "Stats/Stats.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"

#include "WaterInputsSubsystem.generated.h"

struct FResourceSizeEx;

/** Owns registered input objects on the game thread and tracks readiness independently of rendering. */
UCLASS(MinimalAPI)
class UWaterInputsSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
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

	/** Clear membership. Outstanding handles become stale. Game thread only. */
	WATER_API void UnregisterAllWaterInputs();

	/** Inputs last observed as ready. Borrow on the game thread until membership changes; recheck readiness before creating proxies. */
	TConstArrayView<TObjectPtr<const UObject>> GetInputs() const { check(IsInGameThread()); return Inputs; }

private:
	friend class FWaterGameThreadInputRegistrationTest;

	/** Remove the input only if the supplied registration is still current. */
	void UnregisterWaterInput(FObjectKey InputKey, uint64 RegistrationId);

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
};
