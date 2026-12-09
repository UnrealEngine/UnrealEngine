// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "StandardDataStores/SubsonicDataStoreBase.h"
#include "SubsonicExecutor.h"
#include "Templates/SharedPointer.h"
#include "Tickable.h"

#include "SubsonicEventDispatchDataStore.generated.h"

#define UE_API SUBSONICENGINE_API


// Forward Declarations
namespace UE::Subsonic
{
	namespace EventDispatchDataStorePrivate
	{
		class FDataStoreImpl;
	} // namespace EventDispatchDataStorePrivate

	/**
	 * Subsonic data store managing delayed event dispatch, cancel-by-name, and cycle detection. Each
	 * execution carries the parameter store its caller forwards (a Delay Event's overrides), passed to
	 * ExecuteEvent as the event's Event Instance store; a pending one holds it until its delay elapses,
	 * reporting it to GC meanwhile, as a value bound from the triggering event may be a UObject nothing
	 * else holds.
	 */
	UCLASS(MinimalAPI)
	class USubsonicEventDispatchDataStore final : public USubsonicDataStoreBase, public FTickableGameObject
	{
		GENERATED_BODY()

	public:
		USubsonicEventDispatchDataStore();

		//~ Begin USubsonicDataStoreBase interface
		UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		UE_API virtual void Deinitialize() override;
		//~ End USubsonicDataStoreBase interface

		UE_INTERNAL virtual void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor) override;
		UE_INTERNAL virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override;

		static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		// Cancels a pending delayed event identified by DelayName within the given scope.
		UE_INTERNAL void CancelDelayedEventByName(const Core::FExecutorScopeKey& InKey, FName DelayName);

		// Executes the named event with Parameters as its Event Instance store, under a re-entrancy
		// guard. Returns false if a cycle is detected (i.e. this executor is already mid-dispatch from
		// a prior delay event).
		UE_INTERNAL bool ExecuteWithCycleGuard(const Core::FSubsonicExecutor& InExecutor, FName EventName, const FSubsonicParameterStore& Parameters);

		// Schedules (or replaces) a delayed event identified by DelayName within the given scope. Parameters
		// becomes the event's Event Instance store when the delay elapses.
		UE_INTERNAL void ScheduleDelayedEventByName(
			const Core::FExecutorScopeKey& InKey,
			FName DelayName,
			FName EventName,
			FSubsonicParameterStore Parameters,
			float Delay,
			TWeakPtr<const Core::FSubsonicExecutor> WeakExecutor);

		//~ Begin FTickableGameObject interface
		virtual void Tick(float DeltaTime) override;
		virtual bool IsTickableInEditor() const override { return true; }
		virtual TStatId GetStatId() const override;
		//~ End FTickableGameObject interface

	private:
		TSharedPtr<EventDispatchDataStorePrivate::FDataStoreImpl> Impl;
	};
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
