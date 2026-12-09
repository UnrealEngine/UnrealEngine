// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Engine/TimerHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SightProxyRegistry.generated.h"

class UAIPerceptionSystem;
class UAISense;
class UAISense_Sight;
class USightObserver;
class USightPerceivable;

namespace verse
{
	class component;
	class entity;
}

/** Owns the proxies that put Verse sight emitters and detectors into the engine's sight sense. */
UCLASS(MinimalAPI)
class USightProxyRegistry : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Defers changes to the sense's target and listener lists while author Verse runs; Update holds raw pointers into them. */
	struct FSenseCallScope
	{
		/** Takes the registry directly: the proxies are outered to it, so they need no lookup to find it. */
		VERSEPERCEPTION_API explicit FSenseCallScope(USightProxyRegistry* InRegistry);
		VERSEPERCEPTION_API ~FSenseCallScope();

		// Non-copyable: only the constructor raises the depth.
		FSenseCallScope(const FSenseCallScope&) = delete;
		FSenseCallScope& operator=(const FSenseCallScope&) = delete;
		FSenseCallScope(FSenseCallScope&&) = delete;
		FSenseCallScope& operator=(FSenseCallScope&&) = delete;

	private:
		/** The registry whose depth this raised. */
		TWeakObjectPtr<USightProxyRegistry> Registry;
	};

	/** Keeps the proxies alive. The maps key on verse::component, which UHT cannot reflect, so they cannot be UPROPERTYs. */
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	//~ Begin USubsystem interface
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End USubsystem interface

	/** Resolve the registry owning this component's world, or nullptr. */
	static USightProxyRegistry* Get(verse::component* Comp);

	/** Mint a perceivable proxy for this emitter and register it as a sight target. No-op if already registered. */
	/** @return Whether the emitter is enrolled as a sight target once this returns. */
	bool RegisterEmitter(verse::component* Emitter);
	/** Unregister the emitter's target from the sense and drop its proxy. No-op if not registered. */
	void UnregisterEmitter(verse::component* Emitter);

	/** Mint an observer proxy for this detector and register it as a sight listener. No-op if already registered. */
	/** @return Whether the detector is enrolled as a sight listener once this returns. */
	bool RegisterDetector(verse::component* Detector);
	/** Unregister the detector's listener from the sense and drop its proxy. No-op if not registered. */
	void UnregisterDetector(verse::component* Detector);

	/** Drops proxies whose Verse component died without unregistering; the sense queries them every update. */
	void PruneDeadProxies();

	/** Runs the sweep only once every PruneInterval registrations. */
	void PruneDeadProxiesIfDue();

	/** The proxy for whichever registered emitter is attached to this entity, or nullptr if the entity emits no sight. Constant time; the sense calls this per query. */
	USightPerceivable* FindPerceivableForEntity(const verse::entity* Entity) const;
	/** The proxy representing this detector, or nullptr. */
	USightObserver* FindObserver(verse::component* Detector) const;

private:
	/** Registrations since the last sweep. The sweep is linear, so it is amortized across them. */
	int32 RegistrationsSincePrune = 0;

	/** Emitter component -> its perceivable proxy. FObjectKey, since a dead weak pointer matches any other dead one. */
	TMap<FObjectKey, TObjectPtr<USightPerceivable>> Perceivables;

	/** Detector component -> its observer proxy. FObjectKey, for the same reason as Perceivables. */
	TMap<FObjectKey, TObjectPtr<USightObserver>> Observers;

	/** Entity -> the proxy of an emitter attached to it. Keyed on FObjectKey so a recycled address cannot alias a dead entity. */
	TMap<FObjectKey, TObjectPtr<USightPerceivable>> PerceivablesByEntity;

	/** Adds the entity -> proxy entry for a newly registered emitter. */
	void IndexPerceivableByEntity(verse::component* Emitter, USightPerceivable* Perceivable);

	/** Drops this proxy's entity entry, re-pointing it at another emitter on the same entity if one is registered. */
	void UnindexPerceivable(const USightPerceivable* Perceivable);

	/** The world's sight sense, resolved once on first use. Weak; the perception system owns it. */
	TWeakObjectPtr<UAISense_Sight> CachedSightSense;

	/** The world's sight sense, instantiating it on first use. Null only when the world has no perception system. */
	UAISense_Sight* ResolveSightSense();

	/** Queues a migration when a sight sense appears that the registrations are not on. */
	void OnSenseInstantiated(UAISense& Sense);

	/** Moves every registration onto Sight. The first emitter creates the base class, and a game's subclass can arrive later. */
	void ApplyMigration(UAISense_Sight* Sight);

	/** The system OnSenseInstantiated is bound on, kept so teardown can unbind from it. */
	TWeakObjectPtr<UAIPerceptionSystem> SubscribedPerceptionSystem;

	/** Held so the subscription is made once. The AI system does not exist yet when world subsystems initialize, so this cannot be bound there. */
	FDelegateHandle SenseInstantiatedHandle;

	/** A registration deferred because it arrived while the sense was mid-update. */
	struct FPendingSenseOp
	{
		/** The component to register; it may have died by the time the flush runs. */
		TWeakObjectPtr<verse::component> Component;
		/** Enough to unregister once Component has died. */
		FObjectKey Key;
		/** Register, or unregister. */
		bool bRegister = false;
		/** Emitter, or detector. */
		bool bEmitter = false;
	};

	/** Nonzero while Verse reached from a sense update is running. See FSenseCallScope. */
	int32 SenseCallDepth = 0;

	/** Registrations queued while SenseCallDepth was nonzero, in the order they were asked for. */
	TArray<FPendingSenseOp> PendingSenseOps;

	/** Whether a flush is already booked, so a burst of deferred work books one tick, not one each. */
	bool bPendingFlushScheduled = false;

	/** Drops the proxy registered under Key, if any. Needs no live component. */
	void UnregisterEmitterByKey(FObjectKey Key);

	/** Drops the observer registered under Key, if any. Needs no live component. */
	void UnregisterDetectorByKey(FObjectKey Key);

	/** Whether this component's registration has to be queued. */
	bool ShouldDefer(verse::component* Comp) const;

	/** Queues one registration. @return False if nothing will drain it, so the caller must not report success. */
	bool QueueSenseOp(verse::component* Comp, bool bRegister, bool bEmitter);

	/** Books the flush for the next tick; unwinding the scope is still inside the update. @return False if there is no world. */
	bool SchedulePendingFlush();

	/** Senses waiting to be migrated to, in arrival order. Applied by the flush. */
	TArray<TWeakObjectPtr<UAISense>> PendingMigrationSenses;

	/** A sweep that arrived while a sense update was running. Applied by the flush. */
	bool bPendingPrune = false;

	/** Drives the sweep on a timer. Registration traffic alone leaves it idle in a map with few components. */
	FTimerHandle PruneTimerHandle;

	/** Starts the sweep timer on the first registration. Idempotent. */
	void EnsurePruneTimer();

	/** Applies everything queued while the sense was iterating. */
	void FlushPendingSenseOps();
};
