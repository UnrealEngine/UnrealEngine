// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "StandardEventSubscribers/SubsonicEventSubscriberBase.h"
#include "SubsonicExecutor.h"
#include "Templates/SharedPointer.h"
#include "Tickable.h"

#include "SubsonicEventDispatchSubscriber.generated.h"

#define UE_API SUBSONICENGINE_API


// Forward Declarations
namespace UE::Subsonic
{
	namespace EventDispatchSubscriberPrivate
	{
		class FSubscriberImpl;
	} // namespace EventDispatchSubscriberPrivate

	/**
	 * Subsonic Subscriber managing delayed event dispatch, cancel-by-name, and cycle detection. Each
	 * execution carries the parameter store its caller forwards (a Delay Event's overrides), passed to
	 * ExecuteEvent as the event's Event Instance store; a pending one holds it until its delay elapses,
	 * reporting it to GC meanwhile, as a value bound from the triggering event may be a UObject nothing
	 * else holds.
	 */
	UCLASS(MinimalAPI)
	class USubsonicEventDispatchSubscriber final : public USubsonicEventSubscriberBase, public FTickableGameObject
	{
		GENERATED_BODY()

	public:
		USubsonicEventDispatchSubscriber();

		//~ Begin USubsonicEventSubscriberBase interface
		UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		UE_API virtual void Deinitialize() override;
		//~ End USubsonicEventSubscriberBase interface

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
		TSharedPtr<EventDispatchSubscriberPrivate::FSubscriberImpl> Impl;
	};
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
