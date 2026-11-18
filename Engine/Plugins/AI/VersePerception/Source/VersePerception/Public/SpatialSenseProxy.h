// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/NonNullPointer.h"
#include "Containers/Set.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "Perception/AIPerceivableInterface.h"
#include "Perception/AIPerceptionSpatialRegistry.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SpatialSenseProxy.generated.h"

class USpatialSenseProxyRegistry;
enum ECollisionChannel : int;

namespace verse
{
	class component;
	class entity;
	class mesh_component;
	class physics_scene_component;
}

namespace UE::VersePerception
{
	/** The region the spatial sense tests for Participant. @return False while the region is unresolved. */
	VERSEPERCEPTION_API bool ResolveSpatialSenseRegion(const verse::component& Participant, FSenseRegion& OutRegion);

	/** The region the spatial sense tests for Participant; OutVolumeMesh is set to the mesh_component only when the region is a volume. @return False while the region is unresolved. */
	VERSEPERCEPTION_API bool ResolveSpatialSenseRegion(const verse::component& Participant, FSenseRegion& OutRegion, TOptional<verse::mesh_component*>& OutVolumeMesh);
}

/**
 * The handler a language abort was reported against. One component can own several, and each is a separate
 * fault: a component whose OnSpatialChange cannot be instrumented may still deliver noises, or the reverse.
 */
enum class ESpatialAbortHandler : uint8
{
	SpatialTransition,
	NoiseDelivery,
};

/**
 * Puts one Verse spatial sense component into UAIPerceptionSpatialRegistry: a verse::component is built
 * from VNI macros, not UCLASS, so it cannot implement a UINTERFACE. One class serves both roles.
 */
UCLASS(MinimalAPI)
class USpatialSenseProxy : public UObject
	, public IAIPerceivableInterface
	, public IAIPerceptionSpatialRegionInterface
	, public IAIPerceptionSpatialObserverInterface
{
	GENERATED_BODY()

public:
	/**
	 * Bind this proxy to the component it stands for. Called at mint time, and again on each use of the
	 * registry's shared query proxy, which is rebound per pulse - so this must not assume it runs once, and
	 * any state a caller adds here has to be safe to carry across rebinds or be cleared by it.
	 */
	VERSEPERCEPTION_API void Initialize(verse::component* InComponent, USpatialSenseProxyRegistry* InRegistry);

	/** The component this proxy stands for, or null once it has been destroyed. */
	VERSEPERCEPTION_API verse::component* GetComponent() const;

	//~ Begin IAIPerceivableInterface
	VERSEPERCEPTION_API virtual FVector GetPerceptionLocation() const override;
	VERSEPERCEPTION_API virtual FGenericTeamId GetPerceptionTeamId() const override;
	//~ End IAIPerceivableInterface

	//~ Begin IAIPerceptionSpatialRegionInterface
	VERSEPERCEPTION_API virtual bool GetSenseRegion(FSenseRegion& OutRegion) const override;
	VERSEPERCEPTION_API virtual bool SenseRegionContainsPoint(const FVector3f& Point) const override;
	VERSEPERCEPTION_API virtual FObjectKey GetPerceptionOwner() const override;
	//~ End IAIPerceptionSpatialRegionInterface

	//~ Begin IAIPerceptionSpatialObserverInterface
	VERSEPERCEPTION_API virtual bool OnSpatialTransition(const FPerceptionTarget& Other, bool bBegan, bool bInstant) override;
	//~ End IAIPerceptionSpatialObserverInterface

private:
	/** Weak: the component can be destroyed without unregistering, and the registry prunes on the next pass. */
	TWeakObjectPtr<verse::component> Component;

	/** Owns this proxy and the shared per-frame containment cache. Weak; it outers this object. */
	TWeakObjectPtr<USpatialSenseProxyRegistry> Registry;

	/**
	 * Deliveries aborted in a row, reset by any success. Diagnostic only - it never changes whether a
	 * transition is retried, because a detector reported as failing is still owed every transition.
	 */
	int32 ConsecutiveAborts = 0;

	/** Run of aborts that earns one report. */
	static constexpr int32 AbortRunToReport = 16;

	/** Whether this run has been reported, so it is stated once rather than per transition. */
	bool bReportedAbortRun = false;

};

/**
 * Owns the spatial sense proxies and the per-frame containment cache they share. Needs no deferral
 * queue: the registry re-resolves every handle after each delivery.
 */
UCLASS(MinimalAPI)
class USpatialSenseProxyRegistry : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Keeps the proxies alive. The maps key on verse::component, which UHT cannot reflect, so they cannot be UPROPERTYs. */
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	//~ Begin USubsystem interface
	VERSEPERCEPTION_API virtual void Deinitialize() override;
	VERSEPERCEPTION_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End USubsystem interface

	//~ Begin FTickableGameObject interface
	VERSEPERCEPTION_API virtual void Tick(float DeltaTime) override;
	VERSEPERCEPTION_API virtual TStatId GetStatId() const override;
	VERSEPERCEPTION_API virtual bool IsTickable() const override;
	//~ End FTickableGameObject interface

	/**
	 * Unregister and drop every proxy whose Verse component has been destroyed. Needed because this
	 * registry roots its proxies, so the spatial registry's target stays valid and its own prune can never
	 * reclaim a row whose component has gone.
	 */
	VERSEPERCEPTION_API void PruneDeadProxies();

	/** Resolve the registry owning this component's world, or nullptr. */
	static VERSEPERCEPTION_API USpatialSenseProxyRegistry* Get(verse::component* Comp);

	/** Mint a proxy for this emitter and register it. No-op if already registered. */
	VERSEPERCEPTION_API bool RegisterEmitter(verse::component* Emitter);
	/** Unregister the emitter and drop its proxy. No-op if not registered. */
	VERSEPERCEPTION_API void UnregisterEmitter(verse::component* Emitter);

	/** Mint a proxy for this detector and register it, swept so it carries residency. No-op if already registered. */
	VERSEPERCEPTION_API bool RegisterDetector(verse::component* Detector, UClass* EmitterType);
	/** Unregister the detector and drop its proxy. No-op if not registered. */
	VERSEPERCEPTION_API void UnregisterDetector(verse::component* Detector);

	/** The proxy standing for this component, or null. */
	VERSEPERCEPTION_API USpatialSenseProxy* FindProxy(verse::component* Comp) const;

	/**
	 * Claim the one report of this component's un-instrumentable handler, succeeding only the first time.
	 * Held here, not on the proxy, which is dropped whenever neither role holds a row.
	 */
	VERSEPERCEPTION_API bool ClaimLanguageAbortReport(verse::component* Comp, ESpatialAbortHandler Handler);

	/**
	 * Detectors overlapping this emitter, computed on demand so the emitter need not be registered. Backs
	 * the Emit pulse path. Non-const because an unenrolled emitter has no standing proxy and borrows the
	 * shared query one, which is rebound here.
	 */
	VERSEPERCEPTION_API void QueryDetectorOverlaps(verse::component* Emitter, TArray<TNonNullPtr<verse::component>>& OutDetectors);

	/**
	 * Detectors within Radius of Point, matched on scope and emitter type. Backs an engine noise event,
	 * whose Verse emitter component carries identity only and is never registered.
	 */
	VERSEPERCEPTION_API void QueryDetectorsInRadius(
		const FVector3f& Point,
		float Radius,
		const UClass* EmitterClass,
		const FObjectKey& Scope,
		TArray<TNonNullPtr<verse::component>>& OutDetectors) const;

	/** Emitters in this detector's computed overlap set - the backfill source for a late subscriber. */
	VERSEPERCEPTION_API void GetDetectorOverlaps(verse::component* Detector, TArray<TNonNullPtr<verse::component>>& OutEmitters) const;

	/** Number of emitters in this detector's computed overlap set. */
	VERSEPERCEPTION_API int32 GetDetectorOverlapCount(verse::component* Detector) const;

	/** Run one refresh and sweep immediately. Test seam. */
	VERSEPERCEPTION_API void ForceRefreshAndSweep() const;

	/**
	 * Drop every cached containment answer. Called whenever Verse has had the chance to run, since a
	 * handler can move a participant; the broadphase passes themselves only read.
	 */
	VERSEPERCEPTION_API void InvalidateContainmentCache() const;

private:
	/** Turn registry targets back into the components they stand for, dropping any whose proxy has gone. */
	void TargetsToComponents(const TArray<FPerceptionTarget>& Targets, TArray<TNonNullPtr<verse::component>>& OutComponents) const;

public:

	/**
	 * Whether Entity's queryable geometry contains Point. Cached, so one shape query serves every
	 * participant asking about that point within a pass. Bodies are matched by object type, not collision
	 * response; RegionObjectType is the object type of Entity's body.
	 */
	bool IsPointContainedBy(TNotNull<verse::entity*> Entity, const FVector3f& Point, ECollisionChannel RegionObjectType) const;

private:
	/** Component -> its proxy. Keys are weak; values are kept alive by AddReferencedObjects. */
	TMap<TWeakObjectPtr<verse::component>, TObjectPtr<USpatialSenseProxy>> Proxies;

	/**
	 * One reusable proxy for querying on behalf of an emitter that holds no registration, rebound per call
	 * and rooted by AddReferencedObjects. Never stored in Proxies, because it stands for whichever emitter
	 * asked last and a lookup by component must not find it.
	 */
	TObjectPtr<USpatialSenseProxy> QueryProxy;

	/** Bitmask of the object types the containment query searches. Widening it invalidates PointContainerCache. */
	mutable int64 RegionObjectTypeMask = 0;

	/**
	 * Containment answers for this frame, keyed on the scene AND the queried point - the scene because the
	 * answer is scene-specific and two simulations can ask about one world coordinate in a frame, islands
	 * routinely sitting at coincident origins. Mutable: the containment path is const.
	 */
	mutable TMap<TTuple<const verse::physics_scene_component*, FVector3f>, TSet<verse::entity*>> PointContainerCache;

	/** Handlers already reported as un-instrumentable. Outlives their proxies; see ClaimLanguageAbortReport. */
	TSet<TTuple<TWeakObjectPtr<verse::component>, ESpatialAbortHandler>> LanguageAbortReported;

	/** Frame the cache belongs to; a different frame empties it before first use. */
	mutable uint64 CacheFrame = 0;

	/** Mint or find the proxy for this component. */
	USpatialSenseProxy* GetOrCreateProxy(verse::component* Comp);

	/** Drop this component's proxy if neither role holds a registry row, so a refused registration leaves nothing behind. */
	void DropProxyIfUnused(verse::component* Comp, const UAIPerceptionSpatialRegistry* Spatial);
};
