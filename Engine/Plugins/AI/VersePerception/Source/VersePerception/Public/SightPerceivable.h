// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Perception/AIPerceivableInterface.h"
#include "Perception/AISense_Sight.h"
#include "Perception/AISightTargetInterface.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "WorldCollision.h"

#include "SightPerceivable.generated.h"

namespace verse
{
	class component;
	class entity;
}

class USightObserver;
class UWorld;

/** Represents one sight_emitter_component to UAISense_Sight as a UObject. */
UCLASS(MinimalAPI)
class USightPerceivable : public UObject, public IAIPerceivableInterface, public IAISightTargetInterface
{
	GENERATED_BODY()

public:
	/** Binds this proxy to its emitter. Weak, so the proxy must not keep the component or its entity chain alive. */
	void Initialize(verse::component* InEmitter);

	/** The emitter this proxy represents, or null once it has been destroyed. */
	verse::component* GetEmitterComponent() const;

	/**
	 * Adds the actor an interop entity stands for, if any, to the query's ignore list, so a pawn's own capsule does not occlude it.
	 * That is the actor of the entity or of its nearest actor-backed ancestor within its simulation.
	 */
	VERSEPERCEPTION_API static void AddOwningActorExclusion(const UWorld* World, const verse::entity* Entity, FCollisionQueryParams& OutParams);

	/**
	 * Adds every collision body on Entity to the query's ignore lists, including bodies of a mesh_component with no
	 * rigid body, such as a packed mesh, by the component's id.
	 */
	VERSEPERCEPTION_API static void AddEntityBodyExclusions(verse::entity* Entity, FCollisionQueryParams& OutParams);

	//~ Begin IAIPerceivableInterface
	VERSEPERCEPTION_API virtual FVector GetPerceptionLocation() const override;
	VERSEPERCEPTION_API virtual FGenericTeamId GetPerceptionTeamId() const override;
	//~ End IAIPerceivableInterface

	//~ Begin IAISightTargetInterface
	VERSEPERCEPTION_API virtual UAISense_Sight::EVisibilityResult CanBeSeenFrom(const FCanBeSeenFromContext& Context,
		FVector& OutSeenLocation, int32& OutNumberOfLoSChecksPerformed, int32& OutNumberOfAsyncLosCheckRequested,
		float& OutSightStrength, int32* UserData, const FOnPendingVisibilityQueryProcessedDelegate* Delegate) override;
	//~ End IAISightTargetInterface

private:
	/** Outcome of resolving an emitter's visibility points. */
	enum class EPointsResult : uint8
	{
		/** OutPositions holds the emitter's points. */
		Resolved,
		/** The emitter has died or is not emitting, so it is genuinely not visible. */
		NotEmitting,
		/** The resolve aborted, so this query has no opinion either way. */
		Aborted,
	};

	/** Asks Verse for the emitter's visibility points in world space. Never cached; an `origin` can follow a moving socket. */
	EPointsResult GatherVisibilityPositions(TArray<FVector>& OutPositions) const;

	// BH-RULE: Each chained point is traced a frame after the last, and cone and range are not re-checked, as in AFortPawn's offset chain.
	/** One in-flight trace and the points left to try. Chained from each completion, so only the first counts against the sense's budget. */
	struct FPendingSightTrace
	{
		/** Identifies the sense query this chain answers. */
		FAISightQueryID QueryID;
		/** Called once the chain resolves, visible or not. */
		FOnPendingVisibilityQueryProcessedDelegate Delegate;
		/** Where the traces are cast from. Re-read before each chained trace, so a moving detector casts from where it is now. */
		FVector ObserverLocation = FVector::ZeroVector;
		/** Supplies ObserverLocation for each chained trace. Null for an actor listener, and once a Verse proxy dies. */
		TWeakObjectPtr<const USightObserver> Observer;
		/** Whether Observer was set when the query began, which separates a dead proxy from an actor listener. */
		bool bObserverIsVerseDetector = false;
		/** The previous verdict, repeated when a chain step cannot be evaluated. */
		bool bWasVisible = false;
		/** Captured once; the sense's context is gone by the time the chain continues. */
		FCollisionQueryParams Params;
		/** Visibility points not yet traced, world space. */
		TArray<FVector> RemainingPoints;
		/** Original index of each point, reported as UserData so the next query starts where this one resolved. */
		TArray<int32> RemainingIndices;
	};

	/** Repeats the previous verdict when the inputs could not be evaluated. Bounded, since repeating Visible re-arms it. */
	UAISense_Sight::EVisibilityResult HoldPreviousVerdict(const FCanBeSeenFromContext& Context, FVector& OutSeenLocation) const;

	/** Consecutive holds per observer, cleared by any real verdict. One observer's success must not clear another's streak. */
	mutable TMap<FPerceptionListenerID, int32> HoldsByObserver;

	/** Forgets this observer's hold streak, for a query that reached a real verdict. */
	void ClearHolds(const FAISightQueryID& QueryID) const;

	/** Whether the previous Visible may be repeated once more. False for a previous not-visible, or once the cap is spent. */
	bool ConsumeHold(const FAISightQueryID& QueryID, bool bWasVisible) const;

	/** Starts a trace for Pending's first point. Takes ownership only on true; on false Pending is left intact. */
	bool RequestNextTrace(FPendingSightTrace&& Pending);

	/** Trace completion. Resolves the chain, advances to the next point, or reports failure. */
	void OnAsyncTraceProcessed(const FTraceHandle& Handle, FTraceDatum& Datum);

	/** Resolves one visibility point in world space. NotEmitting also covers a point the emitter lacks; Aborted means it could not be evaluated. */
	EPointsResult ResolveVisibilityPosition(int32 Index, FVector& OutPosition) const;

	/** Whether the trace reached the emitter, meaning it recorded no blocking hit. */
	bool IsReachable(const TArray<FHitResult>& Hits) const;

	/** In-flight chains, keyed on the handle the completion callback reports. */
	TMap<FTraceHandle, FPendingSightTrace> PendingTraces;

	/** Bound once, on first async use. */
	FTraceDelegate TraceDelegate;

	/** The emitter component. Weak; the registry decides how long the emitter lives. */
	TWeakObjectPtr<verse::component> Emitter;
};
