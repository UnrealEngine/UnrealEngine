// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BVTree.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Misc/EnumClassFlags.h"
#include "Perception/AIPerceivableInterface.h"
#include "Perception/AIPerceptionTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/Tuple.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "AIPerceptionSpatialRegistry.generated.h"

class AActor;

/**
 * How a participant's region is shaped, and how precisely containment against it can be tested. Shared by
 * actor-backed and non-actor rows, so the cull is written once whatever supplied the geometry.
 */
enum class ESenseRowFlags : uint8
{
	None            = 0,
	/** No usable spatial data this frame: Point and the AABB are untrustworthy, so the row contributes nothing to any overlap set (a prior overlap ends). Cleared when the region next resolves. */
	Unresolved      = 1 << 0,
	/** The region is a volume that can CONTAIN the other side's point. Absent = the region is only a point and can only ever be contained. */
	Volume          = 1 << 1,
	/** The volume resolves at true shape. Volume without this bit falls back to the coarse AABB verdict and warns once. */
	VolumeQueryable = 1 << 2,
	/**
	 * A sphere of FSenseRegion::Radius about Point. Contains a point as a Volume does, but resolves
	 * arithmetically, so it is always exact where a volume can fall back to coarse bounds. Excludes Volume.
	 */
	Radius          = 1 << 3,
};
ENUM_CLASS_FLAGS(ESenseRowFlags);

/**
 * One participant's spatial region: where it is, how far it extends, and how precisely containment can be
 * tested against it.
 */
struct FSenseRegion
{
	/** World-space point at the participant's transform - the thing tested against the OTHER side's volume. For a volume region this is NOT the AABB centre. */
	FVector3f Point = FVector3f::ZeroVector;
	/** Volume AABB min for the coarse cull. Degenerate (== Point) for a point-only region. */
	FVector3f AabbMin = FVector3f::ZeroVector;
	/** Volume AABB max for the coarse cull. Degenerate (== Point) for a point-only region. */
	FVector3f AabbMax = FVector3f::ZeroVector;
	/** This region can CONTAIN the other side's point. False means point-only, which can only ever BE contained. */
	bool bVolume = false;
	/** The volume resolves at true shape. A volume without this keeps the coarse AABB verdict and warns once. */
	bool bQueryable = false;
	/**
	 * Sphere radius about Point when this is a radius region; 0 otherwise. Set together with bRadius.
	 * The AABB is Point +/- Radius, so the shared coarse cull needs no special case.
	 */
	float Radius = 0.f;
	/** This region is a sphere of Radius about Point rather than a volume. Never true alongside bVolume. */
	bool bRadius = false;
};

/** Identifies the inputs a region was computed from. If a later stamp is equal, computing the region again would give the same result. */
struct FSenseRegionStamp
{
	/** Set by the region source. Changes whenever it looks up the objects the region depends on again. */
	uint32 Source = 0;
	/** Set by the region source. Changes whenever the transform that places the region changes. */
	uint64 Transform = 0;
	/** Set by the region source. Changes whenever the containment query starts searching for different things. */
	uint32 Containment = 0;

	/** Equal only when every field is equal, because each field tracks a different input. */
	bool operator==(const FSenseRegionStamp& Other) const
	{
		return Source == Other.Source && Transform == Other.Transform && Containment == Other.Containment;
	}
};

namespace AIPerceptionSpatial
{
	/** The cull primitive: is a point inside an AABB? */
	inline bool PointInAabb(const FVector3f& P, const FVector3f& Min, const FVector3f& Max)
	{
		return P.X >= Min.X && P.X <= Max.X
			&& P.Y >= Min.Y && P.Y <= Max.Y
			&& P.Z >= Min.Z && P.Z <= Max.Z;
	}

	/** The radius cull primitive: is a point inside a sphere? Exact, so it is also the narrowphase. */
	inline bool PointInSphere(const FVector3f& P, const FVector3f& Center, float Radius)
	{
		return FVector3f::DistSquared(P, Center) <= Radius * Radius;
	}

	/** True if this row's region is a volume that can contain the other side's point. */
	inline bool IsVolume(ESenseRowFlags Flags)
	{
		return EnumHasAnyFlags(Flags, ESenseRowFlags::Volume);
	}

	/** True if this row's volume resolves at true shape; a volume without it stays coarse (AABB) and warns. */
	inline bool IsQueryableVolume(ESenseRowFlags Flags)
	{
		return EnumHasAllFlags(Flags, ESenseRowFlags::Volume | ESenseRowFlags::VolumeQueryable);
	}

	/** True if this row's region is a sphere that can contain the other side's point. */
	inline bool IsRadius(ESenseRowFlags Flags)
	{
		return EnumHasAnyFlags(Flags, ESenseRowFlags::Radius);
	}

	/**
	 * Derive a row's classifier bits from a freshly computed region. bResolved is the compute's success; a
	 * failed compute yields Unresolved alone, which excludes the row, and no bit describing the previous
	 * region survives.
	 */
	inline ESenseRowFlags MakeRowFlags(bool bResolved, const FSenseRegion& Region)
	{
		if (!bResolved)
		{
			return ESenseRowFlags::Unresolved;
		}

		ESenseRowFlags Flags = ESenseRowFlags::None;
		if (Region.bVolume)
		{
			Flags |= ESenseRowFlags::Volume;
		}
		if (Region.bQueryable)
		{
			Flags |= ESenseRowFlags::VolumeQueryable;
		}
		if (Region.bRadius)
		{
			Flags |= ESenseRowFlags::Radius;
		}
		return Flags;
	}
}

// Not BlueprintType: the registry reaches these through a Cast, which yields null for a Blueprint implementer.
UINTERFACE(MinimalAPI)
class UAIPerceptionSpatialRegionInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

/**
 * Supplies a region richer than a point-and-radius - a mesh volume, say. Not implementing it falls back
 * to a point plus reach. REENTRANCY: no method here may register or unregister, because the pairwise
 * pass holds row references while it asks.
 */
class IAIPerceptionSpatialRegionInterface
{
	GENERATED_IINTERFACE_BODY()

	/**
	 * Fill OutRegion from live state.
	 *
	 * @return False when there is no usable spatial data this frame; the row becomes Unresolved.
	 */
	virtual bool GetSenseRegion(FSenseRegion& OutRegion) const = 0;

	/**
	 * Does this participant's true shape contain Point?
	 *
	 * Only called for a queryable volume; the registry resolves radius and coarse containment itself.
	 */
	virtual bool SenseRegionContainsPoint(const FVector3f& Point) const { return false; }

	/**
	 * What this participant belongs to when it stands in for something larger. A proxy returns the object
	 * it stands for, so participants sharing a subject never perceive each other; null means it is its own.
	 */
	virtual FObjectKey GetPerceptionOwner() const { return FObjectKey(); }

	/**
	 * Fill OutStamp with values that change whenever anything GetSenseRegion, GetPerceptionOwner, SenseRegionContainsPoint or the scope resolver reads changes. Must not register or unregister anything.
	 *
	 * @return False when no such stamp can be given; the row then refreshes every tick.
	 */
	virtual bool GetSenseRegionStamp(FSenseRegionStamp& OutStamp) const { return false; }
};

// Not BlueprintType: the registry reaches these through a Cast, which yields null for a Blueprint implementer.
UINTERFACE(MinimalAPI)
class UAIPerceptionSpatialObserverInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

/**
 * Receives overlap transitions for a registered detector: the delivery half, kept apart because an
 * engine sense supplies only delivery. May register and unregister freely, including this detector -
 * delivery records the transition before calling out.
 */
class IAIPerceptionSpatialObserverInterface
{
	GENERATED_IINTERFACE_BODY()

	/**
	 * One overlap transition for this detector.
	 *
	 * @param Other     The emitter the transition concerns.
	 * @param bBegan    True for a begin (Active), false for an end (Inactive).
	 * @param bInstant  True for a one-shot pulse that opens no residency.
	 * @return False only for a transient failure to retry next sweep; a permanent refusal returns true.
	 */
	virtual bool OnSpatialTransition(const FPerceptionTarget& Other, bool bBegan, bool bInstant) = 0;
};

/**
 * Geometry and identity common to every row, emitter or detector, actor or non-actor. Nothing here names
 * either kind: what a row can perceive and what it has been told live on the derived types.
 */
USTRUCT()
struct FPerceptionSpatialRow
{
	GENERATED_BODY()

	/**
	 * The participant - an actor or an IAIPerceivableInterface, resolved on demand. Weak through
	 * FPerceptionTarget's own reflected pointer, so one destroyed without unregistering is pruned rather
	 * than dereferenced.
	 */
	UPROPERTY(Transient)
	FPerceptionTarget Target;

	/**
	 * Reach this row was registered with, in centimetres - e.g. a hearing listener's HearingRange.
	 * Used when the target supplies no region of its own.
	 */
	float Radius = 0.f;

	/**
	 * Radius the narrowphase tests, re-resolved every refresh from the region. Distinct from Radius, which
	 * is the registered reach and the *input* to region computation: a target supplying its own region can
	 * name a radius of its own, and that is the one containment must use.
	 */
	float RegionRadius = 0.f;

	/** World-space point at the target's location, re-resolved every refresh. */
	FVector3f Point = FVector3f::ZeroVector;
	/** Bounds of the region, so the shared coarse cull treats every row alike. */
	FVector3f AabbMin = FVector3f::ZeroVector;
	FVector3f AabbMax = FVector3f::ZeroVector;

	/**
	 * Owning scope as an opaque identity. The registry never interprets this - it only compares two
	 * keys - which is what lets the concept live outside this module entirely. See FScopeResolver.
	 */
	FObjectKey Scope;

	/**
	 * What this row belongs to, as an opaque identity. Not the row's own target: one subject can register
	 * several participants, each with its own id, and the self-pair guard compares subjects.
	 */
	FObjectKey Owner;

	/** Per-row state bits. Carries Unresolved when the target could not be read this frame. */
	ESenseRowFlags Flags = ESenseRowFlags::None;

	/** Target's region interface as a raw pointer. It can be invalid after a dispatch, and is safe again once the next refresh has removed dead rows. */
	IAIPerceptionSpatialRegionInterface* RegionSource = nullptr;

	/** Stamp of the inputs the current geometry was computed from. Only valid while bHasStamp is true. */
	FSenseRegionStamp LastStamp;

	/** Whether LastStamp describes the current geometry. False for a new row and after any unstamped refresh. */
	bool bHasStamp = false;

	/** How many frames in a row this row stayed unchanged, up to 255; see KeptFramesForVerdict. */
	uint8 KeptFrames = 0;

	/** RefreshCount when this row's geometry was last computed. */
	uint64 ChangedRefresh = 0;
};

/**
 * One emitter registry row. Emitters are grouped into per-class segments, so a detector's sweep visits only
 * the segments matching its EmitterType and pays no per-row type test.
 */
USTRUCT()
struct FPerceptionSpatialEmitterRow : public FPerceptionSpatialRow
{
	GENERATED_BODY()

	/** RefreshCount when this row was last added or not yet kept long enough. */
	uint64 LastUnsettledRefresh = 0;
};

/** Cull data for four emitter rows, laid out so a detector can test all four at once with SIMD. */
struct FPerceptionSpatialCullBlock
{
	/** Rows per block: one per lane of a 4-wide vector register. */
	static constexpr int32 LaneCount = 4;

	/** Row point X per lane; zero in lanes that PointLanes leaves out. */
	float PointX[LaneCount];
	/** Row point Y per lane; zero in lanes that PointLanes leaves out. */
	float PointY[LaneCount];
	/** Row point Z per lane; zero in lanes that PointLanes leaves out. */
	float PointZ[LaneCount];
	/** Containing bounds min X per lane; zero in lanes that ContainLanes leaves out. */
	float MinX[LaneCount];
	/** Containing bounds min Y per lane; zero in lanes that ContainLanes leaves out. */
	float MinY[LaneCount];
	/** Containing bounds min Z per lane; zero in lanes that ContainLanes leaves out. */
	float MinZ[LaneCount];
	/** Containing bounds max X per lane; zero in lanes that ContainLanes leaves out. */
	float MaxX[LaneCount];
	/** Containing bounds max Y per lane; zero in lanes that ContainLanes leaves out. */
	float MaxY[LaneCount];
	/** Containing bounds max Z per lane; zero in lanes that ContainLanes leaves out. */
	float MaxZ[LaneCount];
	/** One bit per lane for rows with a valid region, whose point can be inside a detector. Padding lanes are 0. */
	uint32 PointLanes = 0;
	/** One bit per lane for rows that are volumes or spheres, so they can contain a detector's point. */
	uint32 ContainLanes = 0;
};

/** One per-emitter-class segment. Dense via swap-remove. */
USTRUCT()
struct FPerceptionSpatialEmitterSegment
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TArray<FPerceptionSpatialEmitterRow> Rows;

	/** Cull data for Rows, four rows per block, rebuilt the first time a sweep uses this segment. */
	TArray<FPerceptionSpatialCullBlock> CullBlocks;

	/** Number of rows with a valid region at the last pack, for the pairs-tested stat. */
	int32 ResolvedRows = 0;

	/** Whether CullBlocks describes Rows for the sweep in progress. Cleared as each sweep begins. */
	bool bPackedForSweep = false;

	/** RefreshCount when a row was last added, removed, or not yet kept long enough. */
	uint64 LastUnsettledRefresh = 0;

	/** Indices of the rows whose LastUnsettledRefresh is at least ChangedRowsSince. Only valid while bChangedRowsComplete is true. */
	TArray<int32> ChangedRows;

	/** Oldest refresh ChangedRows covers. A detector last checked before it cannot use ChangedRows. */
	uint64 ChangedRowsSince = 0;

	/** Whether ChangedRows lists every changed row. False when the list went over AI.PerceptionSpatial.MaxChangedRowsPerSegment. */
	bool bChangedRowsComplete = false;

	int32 Num() const { return Rows.Num(); }
};

/**
 * One detector registry row: an emitter row plus what it pairs with and what it has been told.
 */
USTRUCT()
struct FPerceptionSpatialDetectorRow : public FPerceptionSpatialRow
{
	GENERATED_BODY()

	/** Resolved emitter type this detector pairs with. Weak, so a reloadable class (a project Verse class) can unload. */
	TWeakObjectPtr<UClass> EmitterType;

	/** Emitter segment ids matching EmitterType, extended as emitter classes intern. The sweep visits only these. */
	TArray<int32> MatchingSegments;

	/** RefreshCount at this detector's last sweep, or 0 before its first sweep. */
	uint64 LastSweptRefresh = 0;

	/** RefreshCount when ComputedOverlap was last confirmed current, by a sweep or by the settled check. */
	uint64 LastCheckedRefresh = 0;

	/** Whether the next sweep must run for this detector, even when it is settled. */
	bool bForceSweep = false;

	/** Whether the sweep ran out of time before this detector's turn. It goes first next tick. */
	bool bSweepDeferred = false;

	/**
	 * Computed (geometry) overlap: what the last sweep found. Written wholesale by the sweep, plus a
	 * departing emitter is scrubbed on unregister; read by the dispatch guard and the query accessors.
	 * A detector the sweep time limit deferred keeps its older answer.
	 */
	TSet<FPerceptionTargetId> ComputedOverlap;

	/**
	 * Delivered overlap: emitters told begin with no end yet - the source of truth for what the observer has
	 * been told. Mutated only at delivery or on emitter unregister, never by the sweep, so a re-entrant path
	 * cannot deliver the same transition twice.
	 */
	TSet<FPerceptionTargetId> CurrentOverlap;

	/** Whether this detector takes part in the per-tick sweep. False for a query-only row, which has no continuous phase to track. */
	bool bSwept = false;

	/**
	 * Bounds this row had at the last tree build - the leaf box the tree still holds. Bounds and not a point,
	 * because a region can grow while the row stays put, as a mesh added or scaled in place does.
	 */
	FBox BoundsAtTreeBuild = FBox(ForceInit);

	/**
	 * Whether the lookup tree holds this row. False for one registered since the last build, or left out
	 * of it for being unresolved or dead. Tracked, not inferred from movement: a row the tree never held
	 * has no build bounds to measure against.
	 */
	bool bInTree = false;
};

/**
 * One detector in the query lookup tree, keyed on the target id rather than a row index: rows are kept dense
 * by swap-remove, so an index recorded at build time can come to name a different row. A stale id simply
 * fails to resolve.
 */
struct FPerceptionSpatialTreeElement
{
	FPerceptionTargetId TargetId;

	/** Row bounds as at the last tree build. Queries inflate rather than trusting these to be current. */
	FBox Bounds = FBox(ForceInit);
};

template<> AIMODULE_API FBox TBVTree<FPerceptionSpatialTreeElement>::CalcElementBounds(const FPerceptionSpatialTreeElement& Element);

/**
 * World-scoped registry of perception participants, keyed on FPerceptionTarget so an actor and a
 * non-actor are the same kind of row. In AIModule, so an engine sense can query it without depending on
 * whichever plugin owns the non-actors. Each tick: prune, rebuild regions, diff overlaps, deliver.
 */
UCLASS(MinimalAPI)
class UAIPerceptionSpatialRegistry : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Resolves a participant to the opaque identity of its scope, so participants in different scopes never
	 * match. Injected because the scope concept belongs to another module; with none installed every
	 * participant shares the null key and scope excludes nothing.
	 */
	DECLARE_DELEGATE_RetVal_TwoParams(FObjectKey, FScopeResolver, const UWorld*, const UObject*);

	/** Install the scope resolver, or clear it by passing an unbound one. Owned by the module that defines the scope concept. */
	static AIMODULE_API void SetScopeResolver(FScopeResolver InResolver);

	/** Resolve a participant's scope through the installed resolver, or a null key when none is installed. */
	static AIMODULE_API FObjectKey ResolveScope(const UWorld* World, const UObject* Participant);

	//~ Begin USubsystem interface
	AIMODULE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	AIMODULE_API virtual void Deinitialize() override;
	//~ End USubsystem interface

	//~ Begin FTickableGameObject interface
	AIMODULE_API virtual void Tick(float DeltaTime) override;
	AIMODULE_API virtual TStatId GetStatId() const override;
	AIMODULE_API virtual bool IsTickable() const override;
	//~ End FTickableGameObject interface

	/**
	 * Add a detector, actor or non-actor alike.
	 *
	 * @param Target       Who is listening. Already registered is refused, so one row has one handle.
	 * @param EmitterType  Emitter class this detector pairs with. Null is ignored.
	 * @param Radius       Reach in cm when the target supplies no region. Neither one gives an Unresolved row.
	 * @param bSwept       True to join the sweep and carry residency; false for a query-only listener.
	 */
	AIMODULE_API bool RegisterDetector(const FPerceptionTarget& Target, UClass* EmitterType, float Radius, bool bSwept);

	/** Convenience: register an actor. */
	AIMODULE_API bool RegisterDetector(AActor* Detector, UClass* EmitterType, float Radius, bool bSwept);

	/** Convenience: register a non-actor participant. */
	AIMODULE_API bool RegisterDetector(TNotNull<IAIPerceivableInterface*> Detector, UClass* EmitterType, float Radius, bool bSwept);

	/** Remove a previously-registered detector row. No-op if not registered. */
	AIMODULE_API void UnregisterDetector(const FPerceptionTarget& Target);
	AIMODULE_API void UnregisterDetector(AActor* Detector);
	AIMODULE_API void UnregisterDetector(TNotNull<IAIPerceivableInterface*> Detector);

	/**
	 * Add an emitter - something detectors can perceive.
	 *
	 * @param Target        The emitting participant. An invalid target is ignored.
	 * @param Radius        Reach in centimetres, used when Target supplies no region of its own.
	 * @param EmitterClass  The class detectors match their EmitterType against. Defaults to the target's
	 *                      own class; a proxy must pass the class it stands in for.
	 */
	AIMODULE_API bool RegisterEmitter(const FPerceptionTarget& Target, float Radius, UClass* EmitterClass = nullptr);

	/**
	 * Remove a previously-registered emitter. No-op if not registered. Snapshots the detectors delivered
	 * to, scrubs both overlap sets, then ends over the snapshot - the only chance to close them.
	 */
	AIMODULE_API void UnregisterEmitter(const FPerceptionTarget& Target);

	/** Run one prune, refresh, sweep and dispatch immediately, with no time limits. Used by tests. */
	AIMODULE_API void RefreshAndSweep();

	/**
	 * Detectors overlapping this emitter's region, computed on demand so the emitter need NOT be registered.
	 * Backs one-shot pulses.
	 */
	AIMODULE_API void QueryDetectorsForEmitter(const FPerceptionTarget& Emitter, float Radius, const UClass* EmitterClass, TArray<FPerceptionTarget>& OutDetectors) const;

	/**
	 * Detectors within Radius of Point: a pulse with a place and a reach but no participant behind it, such
	 * as an engine noise event. The same either-way rule as every other pair.
	 */
	AIMODULE_API void QueryDetectorsInRadius(
		const FVector3f& Point,
		float Radius,
		const UClass* EmitterClass,
		const FObjectKey& Scope,
		TArray<FPerceptionTarget>& OutDetectors) const;

	/**
	 * True while this target still holds a row on either side, for a caller that registers as both.
	 *
	 * Takes the target, not its id, because an object index is reused by whatever lands on it next.
	 */
	AIMODULE_API bool IsRegistered(const FPerceptionTarget& Target) const;

	/** Number of emitters in the detector's computed (geometry) overlap set as of the detector's last sweep. */
	AIMODULE_API int32 GetDetectorOverlapCount(const FPerceptionTarget& Detector) const;

	/** True if the emitter is in the detector's computed (geometry) overlap set - raw geometry, which may not yet be dispatched. */
	AIMODULE_API bool IsDetectorOverlapping(const FPerceptionTarget& Detector, const FPerceptionTarget& Emitter) const;

	/** The emitters in the detector's computed overlap set - the backfill source, so a late subscriber sees geometry not yet dispatched. */
	AIMODULE_API void GetDetectorOverlappingEmitters(const FPerceptionTarget& Detector, TArray<FPerceptionTarget>& OutEmitters) const;

	/** Get the number of registered emitters */
	int32 GetEmitterCount() const { return TotalEmitters; }

	/** Get the number of registered detectors */
	int32 GetDetectorCount() const { return DetectorRows.Num(); }

	/**
	 * Build a region for a row from live target state.
	 *
	 * Asks the target for one through IAIPerceptionSpatialRegionInterface, and otherwise builds a sphere of
	 * Radius about FPerceptionTarget::GetPerceptionLocation() - which resolves for an actor and a
	 * perceivable alike, so this path needs no knowledge of which it has.
	 *
	 * @return False when there is no usable spatial data: a dead target, or one whose own region did not
	 *         resolve this frame.
	 */
	static AIMODULE_API bool ComputeRegion(const FPerceptionTarget& Target, float Radius, FSenseRegion& OutRegion);

private:
	/** Detector rows, kept dense by swap-remove. */
	UPROPERTY(Transient)
	TArray<FPerceptionSpatialDetectorRow> DetectorRows;

	/** Target id -> row index into DetectorRows. O(1) unregister; patched on swap-remove. Keyed on the id for the reason sight is: it survives the backing object going away. */
	TMap<FPerceptionTargetId, int32> DetectorHandles;

	/**
	 * Indexed by a dense emitter-class id (== segment id). Growable: the emitter class count is
	 * content-authored. A segment whose class unloads is retired empty, never reused, so an id never names another class.
	 */
	UPROPERTY(Transient)
	TArray<FPerceptionSpatialEmitterSegment> EmitterSegments;

	/** Interned emitter classes. */
	TMap<TWeakObjectPtr<UClass>, int32> EmitterClassIds;

	/** Emitter target id -> (segment id, row-in-segment). Patched on swap-remove. */
	TMap<FPerceptionTargetId, FIntPoint> EmitterRows;

	/** Running total across all segments, so GetEmitterCount and IsTickable stay O(1). */
	int32 TotalEmitters = 0;

	/** One begin/end overlap change found by a sweep, consumed by DispatchTransitions. */
	struct FSpatialTransition
	{
		FPerceptionTarget Detector;
		FPerceptionTarget Emitter;
		bool bBegan = false;
	};
	TArray<FSpatialTransition> LastTransitions;

	/** Detector, emitter and direction of a transition. Identifies a transition waiting in PendingTransitions. */
	using FSpatialTransitionKey = TTuple<FPerceptionTargetId, FPerceptionTargetId, bool>;

	/** Returns the key that identifies Transition in PendingTransitionKeys. */
	static FSpatialTransitionKey MakeTransitionKey(const FSpatialTransition& Transition)
	{
		return MakeTuple(Transition.Detector.GetId(), Transition.Emitter.GetId(), Transition.bBegan);
	}

	/** Transitions the dispatch had no time to deliver. They are delivered first on the next dispatch. */
	TArray<FSpatialTransition> PendingTransitions;

	/** Index of the first entry in PendingTransitions still waiting. The entries before it were already processed. */
	int32 PendingTransitionsStart = 0;

	/** The key of each entry in PendingTransitions. Stops a later sweep from queuing the same transition twice. */
	TSet<FSpatialTransitionKey> PendingTransitionKeys;

	/** Shared teardown: swap-remove the row and clear its side-map entry. No-op if not registered. */
	void RemoveDetectorRow(const FPerceptionTargetId& TargetId);

	/** Shared emitter teardown: scrub it from every detector's overlap sets, swap-remove its segment row, clear side-maps. */
	void RemoveEmitterRow(const FPerceptionTargetId& TargetId, TArray<FPerceptionTarget>& OutOwedEnd);

	/** Drop any row whose target was destroyed without unregistering. */
	void PruneDeadRows();

	/** Retire the segment of every interned class that has unloaded, dropping any rows still filed under it. */
	void RetireDeadEmitterClasses();

	/** Rebuild every row's region, scope and cached region source from live target state. */
	void RefreshRows();

	/** Intern an emitter class to its segment id, extending matching detectors' lists on first sight. */
	int32 InternEmitterClass(UClass* Class);

	/** Whether a refresh applies the per-tick time limits to the sweep and the dispatch. */
	enum class ESweepTimeLimit : uint8
	{
		/** Sweep every detector and deliver every transition. */
		None,
		/** Stop at AI.PerceptionSpatial.MaxSweepTimePerTick and AI.PerceptionSpatial.MaxDispatchTimePerTick. */
		PerTick,
	};

	/** Prune, refresh, sweep and dispatch. */
	void RefreshAndSweepInternal(ESweepTimeLimit TimeLimit);

	/** Diff each swept detector's geometry overlap against what it has been told, into LastTransitions. */
	void SweepAndDiff(ESweepTimeLimit TimeLimit);

	/** Whether nothing that can change Det's overlap has changed since its last check. A new sweep then finds the same overlap. */
	bool IsDetectorSettled(const FPerceptionSpatialDetectorRow& Det) const;

	/** Whether no row in ChangedRows that changed since Det's last check can enter or leave Det's overlap. False when the list is incomplete or starts after Det's last check. */
	bool AreChangedRowsOutOfReach(const FPerceptionSpatialDetectorRow& Det, const FPerceptionSpatialEmitterSegment& Segment) const;

	/** Rebuild each segment's ChangedRowsSince from the oldest check among the swept detectors that match it. */
	void UpdateChangedRowsSince();

	/** Rebuild a segment's cull blocks and resolved-row count from its rows. */
	static void PackSegment(FPerceptionSpatialEmitterSegment& Segment);

	/** Deliver each transition through the detector's observer interface. Consumes PendingTransitions, then LastTransitions. */
	void DispatchTransitions(ESweepTimeLimit TimeLimit);

	/** Deliver one transition. Returns false only for a transient failure the caller should roll back and retry. */
	bool DispatchOne(const FPerceptionTarget& Detector, const FPerceptionTarget& Emitter, bool bBegan, bool bInstant) const;

	/**
	 * True if Row's region contains Point, at true shape when it can and the coarse AABB verdict otherwise.
	 * Called both ways for a pair, which is the one rule: one side's point inside the other's region.
	 */
	bool RegionContainsPoint(const FPerceptionSpatialRow& Row, const FVector3f& Point) const;

	/** True while this id still names a row backed by Obj, so a recycled id is not mistaken for the original. */
	bool IsEmitterStill(const FPerceptionTargetId& TargetId, const UObject* Obj) const;

	/** Raw id presence, for internal callers whose id came from a row and so needs no identity check. */
	bool HasRowForId(const FPerceptionTargetId& TargetId) const
	{
		return EmitterRows.Contains(TargetId) || DetectorHandles.Contains(TargetId);
	}

	/**
	 * The subject behind this id - a row's owner, or its target when it stands for nothing - for naming one
	 * in a log. Diagnostics only: an id alone cannot prove identity, so the result must not drive behaviour.
	 */
	const UObject* FindSubjectForId(const FPerceptionTargetId& TargetId) const;

	/**
	 * The row this target still owns, or null. EVERY lookup by target goes through one of these: an id
	 * alone is a reused object index, so finding the id is not finding the participant. Do not hand-roll it.
	 */
	const FPerceptionSpatialDetectorRow* FindDetectorRow(const FPerceptionTarget& Target) const;
	FPerceptionSpatialDetectorRow* FindDetectorRowMutable(const FPerceptionTarget& Target);
	FPerceptionSpatialEmitterRow* FindEmitterRowMutable(const FPerceptionTarget& Target);

	/** Report a registration that can never resolve a region, so it is not silently inert. */
	void WarnIfPermanentlyInert(const FPerceptionTarget& Target, float Radius, const TCHAR* Role) const;

	/** Log once per target when a pair falls back to the coarse AABB verdict. */
	void WarnCoarseFallback(const FPerceptionTargetId& TargetId, const TCHAR* Reason) const;

	/** Targets already warned about coarse fallback, so it fires once, not every tick. Mutable: RegionContainsPoint is const. */
	mutable TSet<FPerceptionTargetId> CoarseWarnedTargets;

	/** Whether the unattributed coarse-fallback report has been made; see WarnCoarseFallback. */
	mutable bool bWarnedCoarseUnregistered = false;

	/** Detectors already reported for a permanent dispatch refusal, so that error fires once. Mutable: DispatchOne is const. */
	mutable TSet<FPerceptionTargetId> DispatchRefusedDetectors;

	/**
	 * Detector lookup tree, for the query paths only: a query tolerates staleness, the sweep does not.
	 * Rebuilt inside the refresh that already walks every row.
	 */
	TBVTree<FPerceptionSpatialTreeElement> DetectorTree;

	/** Seconds since the last tree build, and the inflation budget's multiplier. */
	float TimeSinceTreeBuild = 0.f;

	/**
	 * Detectors the tree cannot answer for: moved further than the inflation budget covers, or never held.
	 * A set, not an array, because a burst of registrations lands here at once and both insert and dedup
	 * must stay O(1) on a path that runs for every noise event.
	 */
	TSet<FPerceptionTargetId> TreeOverflow;

	/** False when a query must fall back to the full row scan: no tree built yet, or too many rows to index. */
	bool bTreeUsable = false;

	/** Rebuild the tree from current detector geometry and reset the staleness clock. */
	void RebuildDetectorTree();

	/** Re-derive TreeOverflow from how far each row has moved since the build. */
	void UpdateTreeOverflow();

	/**
	 * Candidate detector ids whose build-time bounds may intersect QueryBounds, tree plus overflow.
	 *
	 * @return False when the tree cannot be used and the caller must scan every row instead. Callers must
	 *         honour this: a false return with an empty candidate list is not "no detectors".
	 */
	bool GatherQueryCandidates(const FBox& QueryBounds, TArray<FPerceptionTargetId>& OutCandidates) const;

	/**
	 * Detectors overlapping EmitterRow's region, by the sweep's own bidirectional predicate. The one query
	 * body: every public query funnels here, so a pulse and the sweep cannot disagree.
	 */
	void QueryDetectorsForRegion(
		const FPerceptionSpatialRow& EmitterRow,
		const UClass* EmitterClass,
		TArray<FPerceptionTarget>& OutDetectors) const;

	/** Report any disagreement between the tree path and the full scan. Diagnostic, off by default. */
	void VerifyQueryParity(
		const TArray<FPerceptionTarget>& TreeResult,
		const TArray<FPerceptionTarget>& ScanResult,
		const TCHAR* QueryName) const;

	/** Installed by whichever module owns the scope concept; see FScopeResolver. */
	static AIMODULE_API FScopeResolver ScopeResolver;

	/** Incremented whenever ScopeResolver is replaced, because a row's stamp knows nothing about a different resolver. */
	static uint32 ScopeResolverEpoch;

	/** ScopeResolverEpoch at this registry's last refresh. If it differs, every row's stamp is thrown away. */
	uint32 RefreshedScopeResolverEpoch = 0;

	/** GFrameCounter at the last refresh, so a row's kept-frame count goes up once per frame, however often it refreshes. */
	uint64 LastRefreshFrame = 0;

	/** Number of frames with a refresh. Row changes and sweeps are timed in it, the same unit as KeptFrames. */
	uint64 RefreshCount = 0;

	/** Number of detectors the last sweep left waiting for the time limit. */
	int32 NumDeferredDetectors = 0;

	/** Compare a kept row with a full recompute, and log and fix any difference. */
	void CheckKeptRowParity(FPerceptionSpatialRow& Row, const FSenseRegion& Region, bool bResolved, const FObjectKey& Scope, const FObjectKey& Owner) const;
};
