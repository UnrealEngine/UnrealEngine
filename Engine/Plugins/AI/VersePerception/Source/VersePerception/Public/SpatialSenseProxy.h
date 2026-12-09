// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "UpdateConnector.h"

#include "SpatialSenseProxy.generated.h"

class FExecutionManager;
class USpatialSenseProxyRegistry;
enum ECollisionChannel : int;

namespace verse
{
	class component;
	class entity;
	class mesh_component;
	class physics_scene_component;
	class transform_component;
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
	//~ Begin UObject
	VERSEPERCEPTION_API virtual void BeginDestroy() override;
	//~ End UObject

	VERSEPERCEPTION_API virtual FVector GetPerceptionLocation() const override;
	VERSEPERCEPTION_API virtual FGenericTeamId GetPerceptionTeamId() const override;
	//~ End IAIPerceivableInterface

	//~ Begin IAIPerceptionSpatialRegionInterface
	VERSEPERCEPTION_API virtual bool GetSenseRegion(FSenseRegion& OutRegion) const override;
	VERSEPERCEPTION_API virtual bool SenseRegionContainsPoint(const FVector3f& Point) const override;
	VERSEPERCEPTION_API virtual bool GetSenseRegionStamp(FSenseRegionStamp& OutStamp) const override;
	VERSEPERCEPTION_API virtual FObjectKey GetPerceptionOwner() const override;
	//~ End IAIPerceptionSpatialRegionInterface

	//~ Begin IAIPerceptionSpatialObserverInterface
	VERSEPERCEPTION_API virtual bool OnSpatialTransition(const FPerceptionTarget& Other, bool bBegan, bool bInstant) override;
	//~ End IAIPerceptionSpatialObserverInterface

private:
	/** Finds the objects that Entity's stamp depends on again, and records their current signal serials. */
	void RebuildStampCache(verse::entity& Entity, FExecutionManager& ExecutionManager) const;

	/** Empties the stamp cache and unregisters RegionChangedConnector. */
	void ResetStampCache() const;

	/** Unregisters RegionChangedConnector, if it is registered. */
	void UnregisterRegionChangedConnector() const;

	/** Weak: the component can be destroyed without unregistering, and the registry prunes on the next pass. */
	TWeakObjectPtr<verse::component> Component;

	/** The objects a region stamp depends on, found when the cache was built, and their signal serials at that time. */
	struct FStampCache
	{
		/** Entity the cache was built for. Weak, so a new object at the same address is never mistaken for it. */
		TWeakObjectPtr<verse::entity> Entity;

		/** Transform that places the region. */
		TWeakObjectPtr<const verse::transform_component> Transform;

		/** Transform's transform changed connector. Its serial restarts if it is registered again, so the connector itself is compared too. */
		FUpdateConnectorWeak TransformConnector;

		/** Signal serial of the proxy's RegionChangedConnector at the last build or poll. */
		uint64 RegionSignalSerial = 0;

		/** Mesh's mesh changed connector, when the region is a mesh. */
		FUpdateConnectorWeak MeshConnector;

		/** Signal serial of MeshConnector when the cache was built. A newer serial means the cache must be rebuilt. */
		uint64 MeshSignalSerial = 0;

		/** Mesh the region is read from. */
		TWeakObjectPtr<const verse::mesh_component> Mesh;

		/** Whether the region was a mesh when the cache was built. Adding a mesh to a point region sends no signal, so point regions check for one. */
		bool bRegionIsMesh = false;

		/** The entity and each parent up to the one that owns the watched transform. If a parent changes, or any entry except the last gets a transform, a different transform now places the region. */
		TArray<TWeakObjectPtr<const verse::entity>, TInlineAllocator<2>> Ancestry;

		/** Simulation entity whose physics scene the containment query uses. */
		TWeakObjectPtr<const verse::entity> Simulation;

		/** StampGeneration when the cache was built, so stamps from different builds are never equal. */
		uint32 Generation = 0;

		/** Whether the region can change without any signal, for example a skinned mesh's bounds. If so, no stamp is given. */
		bool bVolatile = false;

		/** Whether the mesh's body was still being created when the cache was built. */
		bool bBodyPending = false;

		/** Whether this cache still matches InEntity: same entity, same transform and mesh connectors, same parents, and no body still being created. */
		bool IsCurrentFor(const verse::entity& InEntity) const;
	};

	/** The stamp cache: unset until built, and reset whenever what it holds may be wrong. */
	mutable TOptional<FStampCache> StampCache;

	/** Incremented on every cache build and whenever the proxy points at another component. It lives outside the cache, so it keeps counting after a reset. */
	mutable uint32 StampGeneration = 0;

	/**
	 * Perception's own node, signaled by the cached transform's connector and, for a mesh region, the mesh's.
	 * An unchanged row reads only this one. Registered with each cache build, unregistered on reset and destroy.
	 */
	mutable FUpdateConnector RegionChangedConnector;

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

	/** Changes whenever the containment query starts looking at more object types, because that can change any answer. */
	uint32 GetContainmentEpoch() const { return ContainmentEpoch; }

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

	/** Incremented each time RegionObjectTypeMask gets a new object type; see GetContainmentEpoch. */
	mutable uint32 ContainmentEpoch = 0;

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

	/** Whether the current cache generation has flushed physics transforms; cleared with the cache. */
	mutable bool bFlushedThisGeneration = false;

	/** Empty the containment cache and start a new generation. The first cache miss in a generation flushes physics transforms. */
	void ResetContainmentCache() const;

	/** Mint or find the proxy for this component. */
	USpatialSenseProxy* GetOrCreateProxy(verse::component* Comp);

	/** Drop this component's proxy if neither role holds a registry row, so a refused registration leaves nothing behind. */
	void DropProxyIfUnused(verse::component* Comp, const UAIPerceptionSpatialRegistry* Spatial);
};
