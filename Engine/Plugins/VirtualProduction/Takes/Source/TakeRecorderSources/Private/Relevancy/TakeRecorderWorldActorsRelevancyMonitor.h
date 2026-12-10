// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "EngineDefines.h"
#include "Misc/CoreMiscDefines.h"
#include "Relevancy/ITakeRecorderRelevancyMonitor.h"
#include "Relevancy/ObjectKeySet.h"
#include "Relevancy/TakeRecorderRelevancyMonitor.h"
#include "TakeRecorderRelevantActorEmptyIncludeBehavior.h"
#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectKey.h"

class AActor;
class APlayerController;
class UCanvas;
class UClass;
class UWorld;
struct FTakeRecorderRelevancyRuleSet;

namespace UE::TakesCore
{

/**
 * Relevancy monitor whose candidates are the actors of one world.
 *
 * Candidates are seeded by class when initialized and then kept up to date from the world's registration, spawn and
 * destruction delegates, so the world is never enumerated per update. An actor spawned during monitoring becomes a
 * candidate once it has finished spawning, so its construction and final transform are in place. That ordering comes from
 * the engine broadcasting the spawn after FinishSpawning, which s.DelayOnActorSpawnedUntilFinishedSpawning enables by default.
 */
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderWorldActorsRelevancyMonitor : public FTakeRecorderRelevancyMonitor
{
public:
	/** Which actor classes may become candidates. */
	struct FClassFilter
	{
		/** Only actors of these classes or their subclasses are candidates. When empty, EmptyIncludeBehavior decides. */
		TSet<TSubclassOf<AActor>> IncludeActorClasses;

		/** Actors of these classes or their subclasses are never candidates. Takes precedence over includes. */
		TSet<TSubclassOf<AActor>> ExcludeActorClasses;

		/** Whether an empty IncludeActorClasses permits no class or every class. */
		ETakeRecorderRelevantActorEmptyIncludeBehavior EmptyIncludeBehavior = ETakeRecorderRelevantActorEmptyIncludeBehavior::RecordNothing;
	};

	/**
	 * Creates a monitor that is not yet watching a world. Call Initialize to start it.
	 *
	 * @param InSettings	Configuration of the monitor.
	 */
	explicit FTakeRecorderWorldActorsRelevancyMonitor(const FTakeRecorderRelevancyMonitorSettings& InSettings);

	/** Name of the show flag under which relevant actors are drawn. */
	static constexpr const TCHAR* ShowFlagName = TEXT("TakeRecorderRelevantActors");

	/** Unbinds every world delegate. */
	virtual ~FTakeRecorderWorldActorsRelevancyMonitor() override;

	/**
	 * Creates the evaluator state of every rule set, seeds the candidate set from InWorld by class, binds the world delegates and
	 * runs one evaluation. Call once per monitor.
	 *
	 * @param InWorld					World to monitor.
	 * @param InRuleSets				Rule sets to evaluate. Null evaluators are ignored. See FTakeRecorderRelevancyMonitorSettings::bRelevantWhenNoEvaluators.
	 * @param InClassFilter				Which actor classes may become candidates.
	 * @param InCandidateFlags			Whether spawned actors, existing actors or both are candidates. None means no actor is.
	 * @return Actors relevant right now. No delegate is fired for them. In FirstChange mode they are already removed from the candidate set.
	 */
	TArray<AActor*> Initialize(
		UWorld& InWorld,
		TConstArrayView<FTakeRecorderRelevancyRuleSet> InRuleSets,
		const FClassFilter& InClassFilter,
		ETakeRecorderRelevancyCandidateFlags InCandidateFlags);

	//~ Begin ITakeRecorderRelevancyMonitor
	/** Evaluates relevancy, then drops a few stored keys of actors that no longer exist. */
	virtual void Update() override;
	//~ End ITakeRecorderRelevancyMonitor

private:
	/** Decides which actor classes may become candidates. */
	struct FClassEvaluator
	{
		/** The class filter in use. Its class sets hold no null entries. Permits nothing until Reset. */
		FClassFilter ClassFilter;

		/** Result of IsClassPermitted per class, so repeated admissions of one class cost a single lookup. */
		TMap<FObjectKey, bool> PermittedClassCache;

		/**
		 * Replaces the class filter and clears the cache. Null entries are dropped from the class sets.
		 *
		 * @param InClassFilter	New class filter.
		 */
		void Reset(const FClassFilter& InClassFilter);

		/** @return True if actors of InClass may be candidates. */
		bool IsClassPermitted(const UClass* InClass);

		/**
		 * Calls InFunc for every actor in InWorld whose class is permitted. An actor may be visited more than once when
		 * include classes overlap.
		 *
		 * @param InWorld	World to iterate.
		 * @param InFunc	Called with each permitted actor.
		 */
		void ForEachPermittedActor(UWorld& InWorld, TFunctionRef<void(AActor*)> InFunc);
	};

	/** Records a permitted actor that has started spawning, so it is admitted only once spawning completes. */
	void HandleActorPreSpawn(AActor* InActor);

	/** Admits an actor whose components have all been registered with the monitored world, unless it is still spawning. */
	void HandleActorRegistered(AActor* InActor);

	/** Admits an actor that has finished spawning, if its spawn started while monitoring. */
	void HandleActorSpawned(AActor* InActor);

	/** Removes an actor whose components are about to be unregistered from the monitored world. */
	void HandleActorUnregistered(AActor* InActor);

	/** Removes an actor that is being destroyed, including one already unregistered. */
	void HandleActorDestroyed(AActor* InActor);

	/** @return True if the candidate flags admit the actor with InActorKey, given whether it spawned during monitoring. */
	bool IsAdmittedByFlags(FObjectKey InActorKey) const;

#if UE_ENABLE_DEBUG_DRAWING
	/**
	 * Draws a box around every candidate that is currently relevant.
	 *
	 * @param InCanvas				Canvas being drawn to. Unused, as the boxes are drawn in world space.
	 * @param InPlayerController	Player controller the view belongs to. Unused.
	 */
	void OnDebugDrawRelevantActors(UCanvas* InCanvas, APlayerController* InPlayerController);

	/** Handle for the debug draw service registration, valid once Initialize has run. */
	FDebugDrawerHandle OnDebugDrawRelevantActorsDelegateHandle;
#endif // UE_ENABLE_DEBUG_DRAWING

	/** Handle for the world's post-register-all-components delegate. */
	FDelegateHandle PostRegisterHandle;

	/** Handle for the world's pre-unregister-all-components delegate. */
	FDelegateHandle PreUnregisterHandle;

	/** Handle for the world's pre-spawn-initialization delegate. */
	FDelegateHandle PreSpawnHandle;

	/** Handle for the world's actor-spawned delegate. */
	FDelegateHandle SpawnedHandle;

	/** Handle for the world's actor-destroyed delegate. */
	FDelegateHandle DestroyedHandle;

	/** Decides which actor classes may become candidates. */
	FClassEvaluator ClassEvaluator;

	/** Whether spawned actors, existing actors or both are candidates. */
	ETakeRecorderRelevancyCandidateFlags CandidateFlags = ETakeRecorderRelevancyCandidateFlags::None;

	/** Permitted actors that have started spawning during monitoring but have not finished. */
	FObjectKeySet PendingSpawnKeys;

	/** Permitted actors that started spawning during monitoring. Only kept when exactly one candidate flag is set. */
	FObjectKeySet SpawnedActorKeys;
};

} // namespace UE::TakesCore
