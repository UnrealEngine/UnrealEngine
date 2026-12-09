// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMassHelper.h"

#include "Engine/World.h"
#include "Entity.h"
#include "EntityCommonFragments.h"
#include "EntityMassTransformQueue.h"
#include "SceneGraphMassLog.h"
#include "SceneGraphMassSubsystem.h"
#include "TransformEntityComponent.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassCommonFragments.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassEngineTypes.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityView.h"
#include "MassSignalSubsystem.h"
#include "MassSubsystemBase.h"
#include "Mass/TestableEnsures.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Net/ReplicatedMovementHandler.h"
#include "ObjectTrace.h"
#include "VisualLogger/VisualLogger.h"

#include "Misc/ScopeExit.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/TypeHash.h"
#include "UObject/UObjectArray.h"

#ifndef UE_SCENE_GRAPH_CREATE_MASS_ENTITY
#define UE_SCENE_GRAPH_CREATE_MASS_ENTITY 1
#endif

DEFINE_LOG_CATEGORY(LogSceneGraphMass);

namespace UE::SceneGraph::Private
{
// For now, we use mass entities only in Editor targets by default if not defined by the project target rules.
// It is also possible to use the console variable explicitly to opt in or override.
static bool bCreateMassEntity = UE_SCENE_GRAPH_CREATE_MASS_ENTITY;
static FAutoConsoleVariableRef CVarRollbackSceneGraphCreateMassEntity(
	TEXT("SceneGraph.CreateMassEntity"), bCreateMassEntity,
	TEXT("Indicates whether SceneGraph entities should create their associated MassEntity"
		" using the composition provided by other components when they get added to the scene."
		"\nCategory: [SceneGraph]"),
	ECVF_Default);

static bool bCreateMassEntityOverride = false;
static FAutoConsoleVariableRef CVarRollbackSceneGraphCreateMassEntityOverride(
	TEXT("SceneGraph.CreateMassEntityOverride"), bCreateMassEntityOverride,
	TEXT("SceneGraph.CreateMassEntity override"),
	ECVF_ReadOnly);

static bool ShouldCreateMassEntity()
{
	return bCreateMassEntity || bCreateMassEntityOverride;
}

static bool bDeferWhileProcessing = true;
static FAutoConsoleVariableRef CVarRollbackSceneGraphMassDeferWhileProcessing(
	TEXT("SceneGraph.Mass.DeferWhileProcessing"), bDeferWhileProcessing,
	TEXT("Routes SceneGraph Mass entity creation and live mutations through the deferred Mass command buffer"
		" when they happen while Mass is processing (e.g., entities added to the scene from actor tick code"
		" running in parallel with Mass processors), instead of calling the synchronous FMassEntityManager API"
		" which is not allowed during processing."
		"\nSet to false to restore the legacy unconditional synchronous calls, which are known to assert"
		" (or silently corrupt in Test/Shipping) when entities are created or mutated while Mass is processing; for debugging only."
		"\nCategory: [SceneGraph]"),
	ECVF_Default);

static bool bDeferTransformPublication = true;
static FAutoConsoleVariableRef CVarRollbackSceneGraphMassDeferTransformPublication(
	TEXT("SceneGraph.Mass.DeferTransformPublication"), bDeferTransformPublication,
	TEXT("Batches SceneGraph transform publication into Mass: transform changes are queued and flushed once per publication pass"
		" (FTransformFragment writes plus one TransformChanged signal per world) instead of being pushed per entity."
		"\nSet to false to roll back to the legacy immediate per-entity publication, which writes the fragment inline"
		" and is known to race a running processor; for A-B measurement only."
		"\nCategory: [SceneGraph]"),
	ECVF_Default);

static bool bBatchEntityCreation = true;
static FAutoConsoleVariableRef CVarRollbackSceneGraphMassBatchEntityCreation(
	TEXT("SceneGraph.Mass.BatchEntityCreation"), bBatchEntityCreation,
	TEXT("Batches SceneGraph Mass entity creation: entities added to the scene within one add operation are collected"
		" (see FScopedEntityCreationBatch) and created through one batched Mass call per (composition, shared values) group"
		" when the outermost operation completes, so archetype resolution and the creation observers run once per group"
		" instead of once per entity."
		"\nSet to false to roll back to the legacy immediate per-entity creation; for A-B measurement only."
		"\nCategory: [SceneGraph]"),
	ECVF_Default);
} // UE::SceneGraph::Private

namespace UE::SceneGraphAPI::Mass
{

/**
 * Per-entity Mass aggregator state, kept in a table keyed by the verse::entity and accessed through the helper API
 * declared in EntityMassHelper.h. Allocated on demand on the first contribution and freed when the
 * entity is uninitialized or destroyed.
 */
struct FEntityMassState
{
	/** Creation progress of the Mass entity representing the owning SceneGraph entity. */
	enum class ECreationState : uint8
	{
		/** Creation not attempted yet: contributions accumulate into the pending composition. */
		Accumulating,

		/**
		 * A handle is reserved and the build is queued (a deferred command while Mass is processing, or an active creation batch scope):
		 * contributions keep accumulating and the build consumes the final composition at flush.
		 */
		BuildPending,

		/** The Mass entity is built: contributions mutate the live entity. */
		Live,

		/**
		 * Creation was attempted and the aggregator owns no live Mass entity: creation was disabled/failed
		 * (root entity, missing subsystem), the entity was destroyed, or a synchronous build is still in
		 * flight higher up the call stack (the state reads Consumed for the duration of that build).
		 * Contributions are ignored.
		 */
		Consumed,
	};

	/**
	 * Handle of the Mass entity representing the SceneGraph entity.
	 * Set while BuildPending (reserved, not built yet) and Live (built).
	 */
	FMassEntityHandle EntityHandle;

	/** Fragments and Tags to add to the Mass entity. */
	FMassElementBitSet Composition;

	/** Container for const shared fragments. */
	FMassArchetypeSharedFragmentValues ConstSharedFragmentValues;

	/** Initial fragment values to set after creating the entity. */
	TArray<FInstancedStruct> InitialFragmentValues;

	/** Structs to convert to const shared fragments when finalizing the composition. */
	TArray<FInstancedStruct> ConstFragmentsToShare;

	/** List of signals to emit after the entity gets created. */
	TArray<FName> InitializationSignals;

	/** Latest global transform recorded by MarkTransformDirty, published by the next FlushDirtyTransforms. */
	FTransform PendingTransform;

	/** See ECreationState. */
	ECreationState CreationState = ECreationState::Accumulating;

	/**
	 * Ownership token for in-flight builds, checked alongside EntityHandle.
	 * Bumped every time an in-flight build is disowned (see DestroyMassEntity), so a build command resuming
	 * after a reentrant cancel can detect the revocation locally instead of relying on handle identity alone
	 * (a fresh state re-created after ResetMassState restarts at 0, which the handle comparison covers).
	 */
	uint32 BuildGeneration = 0;

	/**
	 * True while the owning entity is being removed from the scene and DestroyMassEntity is guaranteed to follow (set by MarkMassEntityPendingDestroy).
	 * Element-removal calls early-out while set: each would pay an archetype move plus an immediate per-entity observer broadcast
	 * for composition the batched entity destroy is about to drop wholesale, with the Remove observers firing once per archetype from that destroy instead.
	 */
	bool bPendingDestroy = false;

	/**
	 * Set while a mark is outstanding for the current EntityHandle (see MarkTransformDirty), and gates re-queuing.
	 * Cleared by the flush as it consumes the entry (whether or not anything is published), by DestroyMassEntity,
	 * and by ReleaseDirtyTransformEntries on world teardown - so it does not track queue membership in either direction.
	 */
	bool bTransformDirty = false;

	/**
	 * Set by a mark on an entity that carries no offset while none is outstanding (see MarkRenderOffsetDirty), and gates re-queuing.
	 * Cleared by the flush as it consumes the entry, by DestroyMassEntity, and by ReleaseRenderOffsetEntries on world teardown.
	 * So it does not track queue membership in either direction.
	 */
	bool bRenderOffsetDirty = false;

	/**
	 * Whether the Mass entity, or the pending composition it will be built from, has FMassRenderOffsetFragment.
	 * What MarkRenderOffsetDirtyIfOriginParentHasOffset reads of the parent or origin of another entity, where a look at the Mass entity would cost a view.
	 * Written where the fragment is staged, and where its addition or its removal is queued.
	 * Cleared with the Mass entity.
	 */
	bool bRenderOffsetStaged = false;

	/** True while contributions should accumulate into the pending composition (creation not attempted yet, or build deferred and not executed yet). */
	bool IsAccumulating() const
	{
		return CreationState == ECreationState::Accumulating || CreationState == ECreationState::BuildPending;
	}

	/** True once the Mass entity is built and contributions mutate it directly. */
	bool IsLive() const
	{
		return CreationState == ECreationState::Live;
	}

	/** True while a handle is reserved and its deferred build command has not executed yet. */
	bool IsBuildPending() const
	{
		return CreationState == ECreationState::BuildPending;
	}
};

/**
 * Per-entity Mass state, stored in a side table keyed by the owning entity rather than as a member on
 * verse::entity - entities that never participate in Mass cost nothing. Entries are created lazily on the
 * first contribution (only while Mass is enabled) and removed explicitly on entity teardown (ResetMassState),
 * or automatically when the owning UObject is destroyed (the FUObjectDeleteListener backstop below).
 *
 * Keyed by UObjectBase* so entity pointers upcast implicitly and NotifyUObjectDeleted needs no downcast.
 * Registration mirrors FUObjectAnnotationSparse: the listener is registered only while the map is non-empty
 * (so when Mass is disabled the map stays empty and the listener is never registered), and the registration
 * lock is always taken before the map lock - matching the object-destruction lock order to avoid deadlock.
 */
class FEntityMassStateStore : public FUObjectArray::FUObjectDeleteListener
{
public:
	FEntityMassState* Find(const verse::entity* Entity)
	{
		UE::TReadScopeLock MapLock(MapMutex);
		const TUniquePtr<FEntityMassState>* Found = Map.Find(Entity);
		return Found ? Found->Get() : nullptr;
	}

	FEntityMassState& FindOrAdd(const verse::entity* Entity)
	{
		FEntityMassState* StatePtr = nullptr;
		bool bProcessRegistration = false;
		{
			UE::TWriteScopeLock MapLock(MapMutex);
			const bool bWasEmpty = (Map.Num() == 0);
			TUniquePtr<FEntityMassState>& Owner = Map.FindOrAdd(Entity);
			if (!Owner)
			{
				Owner = MakeUnique<FEntityMassState>();
			}
			StatePtr = Owner.Get();
			bProcessRegistration = bWasEmpty;
		}
		if (bProcessRegistration)
		{
			ProcessRegistration();
		}
		return *StatePtr;
	}

	void Remove(const verse::entity* Entity)
	{
		RemoveByKey(Entity);
	}

	virtual void NotifyUObjectDeleted(const UObjectBase* Object, int32 /*Index*/) override
	{
		RemoveByKey(Object);
	}

	virtual void OnUObjectArrayShutdown() override
	{
		{
			UE::TWriteScopeLock MapLock(MapMutex);
			Map.Empty();
			bRegistered = false;
		}
		GUObjectArray.RemoveUObjectDeleteListener(this);
	}

	virtual SIZE_T GetAllocatedSize() const override
	{
		UE::TReadScopeLock MapLock(MapMutex);
		return Map.GetAllocatedSize();
	}

private:
	void RemoveByKey(const UObjectBase* Object)
	{
		bool bProcessRegistration = false;
		{
			UE::TWriteScopeLock MapLock(MapMutex);
			const bool bHadElements = (Map.Num() > 0);
			Map.Remove(Object);
			bProcessRegistration = bHadElements && (Map.Num() == 0);
		}
		if (bProcessRegistration)
		{
			ProcessRegistration();
		}
	}

	void ProcessRegistration()
	{
		// Take the delete-listeners mutex before MapMutex to match the object-destruction lock order
		// (RemoveObjectFromDeleteListeners -> NotifyUObjectDeleted -> MapMutex) and avoid deadlock.
		GUObjectArray.LockUObjectDeleteListeners();
		ON_SCOPE_EXIT
		{
			GUObjectArray.UnlockUObjectDeleteListeners();
		};

		UE::TWriteScopeLock MapLock(MapMutex);
		if (Map.Num() == 0)
		{
			if (bRegistered)
			{
				GUObjectArray.RemoveUObjectDeleteListener(this);
				bRegistered = false;
			}
		}
		else if (!bRegistered)
		{
			GUObjectArray.AddUObjectDeleteListener(this);
			bRegistered = true;
		}
	}

	mutable FTransactionallySafeRWLock MapMutex;
	TMap<const UObjectBase*, TUniquePtr<FEntityMassState>> Map;
	bool bRegistered = false;
};

static FEntityMassStateStore GEntityMassStates;

//~ Internal helpers ----------------------------------------------------------------------------

static FEntityMassState* GetState(TNotNull<const verse::entity*> Entity)
{
	return GEntityMassStates.Find(Entity);
}

static void EnsureMassEntityCreatedInternal(TNotNull<verse::entity*> Entity, bool bAllowBatching);

//~ Batched creation scope ------------------------------------------------------------------------

/**
 * One creation queued by an active FScopedEntityCreationBatch scope (see EnsureMassEntityCreated).
 * Carries the same ownership keys as the deferred per-entity build command:
 * the flush re-resolves the side-table state and releases the reserved handle when the entry no longer owns it (entity destroyed or build disowned between queue and flush).
 */
struct FPendingEntityCreation
{
	TWeakObjectPtr<verse::entity> Entity;
	TWeakObjectPtr<UWorld> World;
	FMassEntityHandle EntityHandle;
	uint32 BuildGeneration = 0;
};

// Collector behind FScopedEntityCreationBatch, flushed by the outermost scope (game-thread only, like the creation API).
static int32 GEntityCreationBatchScopeDepth = 0;
static TArray<FPendingEntityCreation> GPendingEntityCreations;

/**
 * Drops every entry in the queue, releasing the dirty flag each one holds.
 * Abandoning an entry without releasing its flag stops the entity publishing transforms for the rest of its life:
 * bTransformDirty is what gates re-queuing in MarkTransformDirty.
 * The handle comparison stops a stale entry clearing the flag of a newer Mass incarnation, which owns its own entry.
 */
static void ReleaseDirtyTransformEntries(FSceneGraphMassTransformQueue& Queue)
{
	for (const FSceneGraphMassTransformQueue::FEntry& Entry : Queue.Entries)
	{
		const verse::entity* Entity = Entry.Entity.Get();
		FEntityMassState* StatePtr = Entity ? GetState(Entity) : nullptr;
		if (StatePtr && StatePtr->EntityHandle == Entry.EntityHandle)
		{
			StatePtr->bTransformDirty = false;
		}
	}
	Queue.Entries.Reset();
}

/**
 * Whether Entry is the mark the dirty flag of State stands for.
 * An entry that recorded a Mass entity stands for that entity alone: once it is destroyed, the flag belongs to the next mark.
 */
static bool OwnsRenderOffsetMark(const FEntityMassState& State, const FSceneGraphMassTransformQueue::FEntry& Entry)
{
	return !Entry.EntityHandle.IsSet() || Entry.EntityHandle == State.EntityHandle;
}

/**
 * Whether Queue is the queue of the world Entity is in now, or Entity is in no world.
 * An entity that moved to another world left its entries behind, and its flag belongs to the queue of its new world.
 * The Mass entity it has there can carry the handle the one it had here did: the two worlds number their entities apart.
 */
static bool IsInWorldOfQueue(const FSceneGraphMassTransformQueue& Queue, const verse::entity& Entity)
{
	const UWorld* World = Entity.GetWorld();
	USceneGraphMassSubsystem* Subsystem = World != nullptr ? UWorld::GetSubsystem<USceneGraphMassSubsystem>(World) : nullptr;
	return Subsystem == nullptr || &Subsystem->GetTransformQueue() == &Queue;
}

/** Empties the render offset queue, releasing the flag each entry holds. */
static void ReleaseRenderOffsetEntries(FSceneGraphMassTransformQueue& Queue)
{
	for (const FSceneGraphMassTransformQueue::FEntry& Entry : Queue.GetQueuedRenderOffsets())
	{
		const verse::entity* Entity = Entry.Entity.Get();
		FEntityMassState* StatePtr = Entity ? GetState(Entity) : nullptr;
		if (StatePtr != nullptr && OwnsRenderOffsetMark(*StatePtr, Entry) && IsInWorldOfQueue(Queue, *Entity))
		{
			StatePtr->bRenderOffsetDirty = false;
		}
	}
	Queue.ResetRenderOffsets();
}

static void FlushWorldQueue(TNotNull<UWorld*> World, FSceneGraphMassTransformQueue& Queue);

static void AddInitializationFragmentToState(FEntityMassState& State, const verse::entity* Entity, FConstStructView Fragment)
{
	const UScriptStruct* FragmentType = Fragment.GetScriptStruct();
	checkf(UE::Mass::IsA<FMassFragment>(FragmentType), TEXT("Given struct doesn't represent a valid fragment type. Make sure to inherit from FMassFragment or one of its child-types."));

	UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Added initialization fragment '%ls' to '%ls'", *GetNameSafe(FragmentType), *GetPathNameSafe(Entity));

	State.Composition.Add(FragmentType);
	if (const FInstancedStruct* PendingValue = State.InitialFragmentValues.FindByPredicate(FStructTypeEqualOperator(FragmentType)))
	{
		// Two contributors staging the same fragment type is an ownership conflict:
		// the surviving value would depend on component initialization order.
		// A setter that legitimately rewrites a staged value goes through AddFragmentInstance(s) instead.
		testableEnsureMsgf(FragmentType->CompareScriptStruct(PendingValue->GetMemory(), Fragment.GetMemory(), PPF_None)
			, "Initialization fragment '%ls' staged twice with different values on '%ls'", *GetNameSafe(FragmentType), *GetPathNameSafe(Entity));
	}
	else
	{
		State.InitialFragmentValues.Emplace(Fragment);
	}
}

static void RemoveInitializationFragmentFromState(FEntityMassState& State, const verse::entity* Entity, TNotNull<const UScriptStruct*> FragmentType)
{
	checkf(UE::Mass::IsA<FMassFragment>(FragmentType), TEXT("Given struct doesn't represent a valid fragment type. Make sure to inherit from FMassFragment or one of its child-types."));

	UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Removed initialization fragment '%ls' from '%ls'", *GetNameSafe(FragmentType), *GetPathNameSafe(Entity));

	if (State.Composition.Contains(FragmentType))
	{
		State.Composition.Remove(FragmentType);
		State.InitialFragmentValues.RemoveAll(
			[FragmentType](const FInstancedStruct& Fragment)
			{
				return Fragment.GetScriptStruct() == FragmentType;
			});
	}
	else if (State.InitialFragmentValues.ContainsByPredicate(FStructTypeEqualOperator(FragmentType)))
	{
		State.InitialFragmentValues.RemoveAll(
			[FragmentType](const FInstancedStruct& Fragment)
			{
				return Fragment.GetScriptStruct() == FragmentType;
			});
	}
}

static void AddConstSharedFragmentToState(FEntityMassState& State, const verse::entity* Entity, const FConstSharedStruct& SharedFragment)
{
	const UScriptStruct* FragmentType = SharedFragment.GetScriptStruct();
	if (ensureMsgf(UE::Mass::IsA<FMassConstSharedFragment>(FragmentType)
		, TEXT("Given struct doesn't represent a valid const shared fragment type. Make sure to inherit from FMassConstSharedFragment or one of its child-types.")))
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Added initialization const shared fragment '%ls' to '%ls'", *GetNameSafe(FragmentType), *GetPathNameSafe(Entity));

		if (!State.Composition.Contains(FragmentType))
		{
			State.Composition.Add(FragmentType);
			State.ConstSharedFragmentValues.Add(SharedFragment);
		}
#if DO_ENSURE
		else
		{
			const FConstSharedStruct* Struct = State.ConstSharedFragmentValues.GetConstSharedFragments().FindByPredicate(FStructTypeEqualOperator(SharedFragment));
			ensureMsgf(Struct && *Struct == SharedFragment, TEXT("Adding 2 different const shared fragments of the same type is not allowed"));
		}
#endif // DO_ENSURE
	}
}

// Records an interned const-shared value in the state's creation bookkeeping.
// A value for an already-interned type replaces the interned instance instead of double-adding:
// it is a swap queued after an earlier interning pass of the same flush, or after a previous incarnation's build, and the latest value must win like the live swap path.
static void RecordInternedConstSharedFragment(FEntityMassState& State, const TNotNull<const verse::entity*> Entity, FConstSharedStruct& Interned)
{
	if (State.Composition.Contains(Interned.GetScriptStruct()))
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Replaced interned const shared fragment '%ls' on '%ls'", *GetNameSafe(Interned.GetScriptStruct()), *GetPathNameSafe(Entity));

		State.ConstSharedFragmentValues.ReplaceSharedFragments<FConstSharedStruct>(MakeArrayView(&Interned, 1));
	}
	else
	{
		AddConstSharedFragmentToState(State, Entity, Interned);
	}
}

// Queues a mutation of a live (built) Mass entity for the next command flush, where synchronous mutation is sanctioned.
// A single shared ChangeComposition operation type keeps live mutations in push order relative to each other, after deferred creations and before deferred destructions.
// Do not switch to the typed AddElements/RemoveElements commands: the flush replays commands grouped by operation type
// and those live in separate Add/Remove buckets, so an add/remove/add sequence would replay as [adds][remove] and net the element removed.
// The mutation captures its payload by value and re-validates the handle at execution time - the entity may have been destroyed between push and flush.
template <typename TMutationFunc>
static void PushLiveMutationCommand(FMassEntityManager& EntityManager, const FMassEntityHandle EntityHandle, TMutationFunc&& Mutation)
{
	ensureMsgf(IsInGameThread(), TEXT("%hs: deferring a Mass entity mutation requires the game thread"), __FUNCTION__);
	EntityManager.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
		[EntityHandle, Mutation = Forward<TMutationFunc>(Mutation)](FMassEntityManager& Manager)
		{
			if (Manager.IsEntityValid(EntityHandle) && Manager.IsEntityBuilt(EntityHandle))
			{
				Mutation(Manager, EntityHandle);
			}
		});
}

// Applies a mutation to a live (built) Mass entity: synchronously when the sync API is allowed, otherwise through PushLiveMutationCommand.
// Callers that need to branch themselves (e.g., to return a deferred-specific result) test the same condition and call PushLiveMutationCommand directly.
template <typename TMutationFunc>
static void ApplyLiveMutation(FMassEntityManager& EntityManager, const FMassEntityHandle EntityHandle, TMutationFunc&& Mutation)
{
	if (UE::SceneGraph::Private::bDeferWhileProcessing && EntityManager.RequiresDeferredCommands())
	{
		PushLiveMutationCommand(EntityManager, EntityHandle, Forward<TMutationFunc>(Mutation));
	}
	else
	{
		Mutation(EntityManager, EntityHandle);
	}
}

//~ Aggregator lifecycle / existence ------------------------------------------------------------

bool IsMassEnabled()
{
	return UE::SceneGraph::Private::ShouldCreateMassEntity();
}

bool RequestMassCore(const TNotNull<UWorld*> World)
{
	return UMassSubsystemBase::RequestCoreForWorld<USceneGraphMassSubsystem>(World);
}

// Returns the entity's Mass state, creating it on demand. Returns nullptr when Mass is disabled, in
// which case no state is allocated and the caller's contribution is dropped.
static FEntityMassState* GetOrCreateState(TNotNull<verse::entity*> Entity)
{
	if (!IsMassEnabled())
	{
		return nullptr;
	}

	FEntityMassState& State = GEntityMassStates.FindOrAdd(Entity);

	// Late first contribution: if the entity is already in the scene, create the Mass entity now,
	// mirroring how SyncComponentNotificationState advanced a freshly-created transient component to the owning entity's current notification state.
	// Never batched, even inside a creation batch scope: the late contributor keeps the legacy build timing, exactly like the transient component it replaced.
	if (State.CreationState == FEntityMassState::ECreationState::Accumulating && Entity->IsInScene())
	{
		EnsureMassEntityCreatedInternal(Entity, /*bAllowBatching*/ false);

		// The build's creation observers can reenter SceneGraph teardown and delete or replace the entry: re-resolve instead of returning the possibly dangling reference bound above.
		return GetState(Entity);
	}

	return &State;
}

void GetOrCreateMassState(TNotNull<verse::entity*> Entity)
{
	GetOrCreateState(Entity);
}

bool HasMassState(TNotNull<const verse::entity*> Entity)
{
	return GetState(Entity) != nullptr;
}

//~ Contribution / live-mutation API ------------------------------------------------------------

void AddInitializationFragment(TNotNull<verse::entity*> Entity, FConstStructView Fragment)
{
	if (FEntityMassState* State = GetOrCreateState(Entity))
	{
		AddInitializationFragmentToState(*State, Entity, Fragment);
	}
}

void RemoveInitializationFragment(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> FragmentType)
{
	FEntityMassState* State = GetState(Entity);
	if (State && State->IsAccumulating())
	{
		RemoveInitializationFragmentFromState(*State, Entity, FragmentType);
	}
}

void AddInitializationSignal(TNotNull<verse::entity*> Entity, FName SignalName)
{
	if (FEntityMassState* State = GetOrCreateState(Entity))
	{
		State->InitializationSignals.Add(SignalName);
	}
}

void AddTag(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> DesiredTagType)
{
	FEntityMassState* StatePtr = GetOrCreateState(Entity);
	if (StatePtr == nullptr)
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	// MassEntity already created
	if (State.IsLive())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			ApplyLiveMutation(EntitySubsystem->GetMutableEntityManager(), State.EntityHandle
				, [TagType = &*DesiredTagType](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
				{
					Manager.AddTagToEntity(EntityHandle, TagType);
				});

			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Added tag '%ls' to '%ls' [%ls]"
				, *GetNameSafe(DesiredTagType)
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));
		}
	}
	// Entity not created yet so we add the tag to the composition
	else if (State.IsAccumulating())
	{
		if (!State.Composition.Contains(DesiredTagType))
		{
			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Added initialization tag '%ls' to '%ls'"
				, *GetNameSafe(DesiredTagType)
				, *GetPathNameSafe(Entity));

			State.Composition.Add(DesiredTagType);
		}
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}
}

void RemoveTag(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> TagTypeToRemove)
{
	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr)
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	// Teardown in progress: the upcoming batched destroy drops the whole composition.
	// Only for a built entity - the destroy drops nothing from a pending composition, so suppressing the removal there
	// would leave the element in State.Composition for a later re-add.
	if (State.bPendingDestroy && State.IsLive())
	{
		return;
	}

	// MassEntity already created
	if (State.IsLive())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			ApplyLiveMutation(EntitySubsystem->GetMutableEntityManager(), State.EntityHandle
				, [TagType = &*TagTypeToRemove](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
				{
					Manager.RemoveTagFromEntity(EntityHandle, TagType);
				});

			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Removed tag '%ls' from '%ls' [%ls]"
				, *GetNameSafe(TagTypeToRemove)
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));
		}
	}
	// Entity not created yet so we remove the tag from the composition
	else if (State.IsAccumulating())
	{
		if (State.Composition.Contains(TagTypeToRemove))
		{
			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Removed initialization tag '%ls' from '%ls'"
				, *GetNameSafe(TagTypeToRemove)
				, *GetPathNameSafe(Entity));

			State.Composition.Remove(TagTypeToRemove);
		}
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}
}

void AddFragmentInstances(TNotNull<verse::entity*> Entity, TConstArrayView<FConstStructView> Fragments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::AddFragmentInstances);

	if (Fragments.IsEmpty())
	{
		return;
	}

	FEntityMassState* StatePtr = GetOrCreateState(Entity);
	if (StatePtr == nullptr)
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	// MassEntity already created
	if (State.IsLive())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			UE_SUPPRESS(LogSceneGraphMass, Verbose,
				{
					for (const FConstStructView& Fragment : Fragments)
					{
						UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Added fragment instance '%ls' to '%ls' [%ls]"
							, *GetNameSafe(Fragment.GetScriptStruct())
							, *GetPathNameSafe(Entity)
							, *LexToString(State.EntityHandle));
					}
				})

			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			if (UE::SceneGraph::Private::bDeferWhileProcessing && EntityManager.RequiresDeferredCommands())
			{
				// The command runs at the next flush, past the lifetime of the caller's fragments, so the payload owns its values.
				TArray<FInstancedStruct> FragmentInstances;
				FragmentInstances.Reserve(Fragments.Num());
				for (const FConstStructView& Fragment : Fragments)
				{
					FragmentInstances.Emplace(Fragment);
				}

				PushLiveMutationCommand(EntityManager, State.EntityHandle
					, [FragmentInstances = MoveTemp(FragmentInstances)](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
					{
						Manager.AddFragmentInstanceListToEntity(EntityHandle, FragmentInstances);
					});
			}
			else
			{
				EntityManager.AddFragmentInstanceListToEntity(State.EntityHandle, Fragments);
			}
		}
	}
	// Entity not created yet so we add the fragments to the composition
	else if (State.IsAccumulating())
	{
		// Setter semantics: a later write replaces the staged value, as it does on a live entity.
		for (const FConstStructView& Fragment : Fragments)
		{
			if (FInstancedStruct* PendingValue = State.InitialFragmentValues.FindByPredicate(FStructTypeEqualOperator(Fragment.GetScriptStruct())))
			{
				PendingValue->InitializeAs(Fragment.GetScriptStruct(), Fragment.GetMemory());
			}
			else
			{
				AddInitializationFragmentToState(State, Entity, Fragment);
			}
		}
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}
}

void AddFragmentInstance(TNotNull<verse::entity*> Entity, FConstStructView Fragment)
{
	AddFragmentInstances(Entity, MakeArrayView(&Fragment, 1));
}

void ModifyFragment(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> FragmentType, TFunction<void(FStructView)> Mutation)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::ModifyFragment);

	FEntityMassState* StatePtr = GetOrCreateState(Entity);
	if (StatePtr == nullptr)
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	// MassEntity already created
	if (State.IsLive())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Modified fragment '%ls' on '%ls' [%ls]"
				, *GetNameSafe(FragmentType)
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));

			ApplyLiveMutation(EntitySubsystem->GetMutableEntityManager(), State.EntityHandle
				, [FragmentType, Mutation = MoveTemp(Mutation)](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
				{
					if (const FStructView Fragment = Manager.GetFragmentDataStruct(EntityHandle, FragmentType); Fragment.IsValid())
					{
						Mutation(Fragment);
					}
					else
					{
						// The edit runs as the initializer, so the Add observers see the edited value rather than the default one.
						Manager.AddFragmentToEntity(EntityHandle, FragmentType
							, [&Mutation](void* FragmentMemory, const UScriptStruct& Type) { Mutation(FStructView(&Type, static_cast<uint8*>(FragmentMemory))); });
					}
				});
		}
	}
	// Entity not created yet so we edit the staged value
	else if (State.IsAccumulating())
	{
		FInstancedStruct* PendingValue = State.InitialFragmentValues.FindByPredicate(FStructTypeEqualOperator(FragmentType));
		if (PendingValue == nullptr)
		{
			AddInitializationFragmentToState(State, Entity, FConstStructView(FInstancedStruct(FragmentType)));
			PendingValue = State.InitialFragmentValues.FindByPredicate(FStructTypeEqualOperator(FragmentType));
		}
		Mutation(FStructView(FragmentType, PendingValue->GetMutableMemory()));
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}
}

// Writes each value over the fragment Current holds for its type when the two differ, and collects the signal given with it.
// TFindCurrent takes a fragment type and returns the FStructView of the value held for it, invalid when there is none.
template <typename TFindCurrent>
static void WriteChangedFragments(const TConstArrayView<FFragmentPublication> Publications, TFindCurrent&& FindCurrent, TArray<FName, TInlineAllocator<4>>& OutSignals)
{
	for (const FFragmentPublication& Publication : Publications)
	{
		const UScriptStruct* FragmentType = Publication.Fragment.GetScriptStruct();
		const FStructView Current = FindCurrent(FragmentType);
		if (!Current.IsValid() || FragmentType->CompareScriptStruct(Current.GetMemory(), Publication.Fragment.GetMemory(), PPF_None))
		{
			continue;
		}

		FragmentType->CopyScriptStruct(Current.GetMemory(), Publication.Fragment.GetMemory());
		if (!Publication.SignalOnChange.IsNone())
		{
			OutSignals.AddUnique(Publication.SignalOnChange);
		}
	}
}

// The live half of SetFragmentsIfChanged, run synchronously or from its deferred command.
static void WriteChangedLiveFragments(FMassEntityManager& Manager
	, const FMassEntityHandle EntityHandle
	, const TConstArrayView<FFragmentPublication> Publications
	, UMassSignalSubsystem* SignalSubsystem)
{
	TArray<FName, TInlineAllocator<4>> Signals;
	WriteChangedFragments(Publications
		, [&Manager, EntityHandle](const UScriptStruct* FragmentType) { return Manager.GetFragmentDataStruct(EntityHandle, FragmentType); }
		, Signals);

	if (SignalSubsystem != nullptr)
	{
		for (const FName SignalName : Signals)
		{
			SignalSubsystem->SignalEntity(SignalName, EntityHandle);
		}
	}
}

void SetFragmentsIfChanged(TNotNull<verse::entity*> Entity, TConstArrayView<FFragmentPublication> Publications)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::SetFragmentsIfChanged);

	for (const FFragmentPublication& Publication : Publications)
	{
		checkf(UE::Mass::IsA<FMassFragment>(Publication.Fragment.GetScriptStruct())
			, TEXT("%hs takes per-entity fragments: '%s' does not derive from FMassFragment"), __FUNCTION__, *GetNameSafe(Publication.Fragment.GetScriptStruct()));
	}

	// No state means no contribution was ever made, so the entity carries none of the fragments.
	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr || Publications.IsEmpty())
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	// MassEntity already created
	if (State.IsLive())
	{
		const UWorld* World = Entity->GetWorld();
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World))
		{
			UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(World);
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			if (UE::SceneGraph::Private::bDeferWhileProcessing && EntityManager.RequiresDeferredCommands())
			{
				// The command runs at the next flush, past the lifetime of the caller's values, so the payload owns them.
				// The live fragments lag the writes already queued in this window, so the comparison waits for the flush as well.
				TArray<FInstancedStruct> Values;
				TArray<FName, TInlineAllocator<4>> SignalNames;
				Values.Reserve(Publications.Num());
				SignalNames.Reserve(Publications.Num());
				for (const FFragmentPublication& Publication : Publications)
				{
					Values.Emplace(Publication.Fragment);
					SignalNames.Add(Publication.SignalOnChange);
				}

				PushLiveMutationCommand(EntityManager, State.EntityHandle
					, [Values = MoveTemp(Values), SignalNames = MoveTemp(SignalNames), WeakSignalSubsystem = TWeakObjectPtr<UMassSignalSubsystem>(SignalSubsystem)]
						(FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
					{
						TArray<FFragmentPublication, TInlineAllocator<4>> QueuedPublications;
						QueuedPublications.Reserve(Values.Num());
						for (int32 Index = 0; Index < Values.Num(); ++Index)
						{
							QueuedPublications.Add({ FConstStructView(Values[Index]), SignalNames[Index] });
						}
						WriteChangedLiveFragments(Manager, EntityHandle, QueuedPublications, WeakSignalSubsystem.Get());
					});
			}
			else
			{
				WriteChangedLiveFragments(EntityManager, State.EntityHandle, Publications, SignalSubsystem);
			}
		}
	}
	// Entity not created yet so we compare against the staged values
	else if (State.IsAccumulating())
	{
		TArray<FName, TInlineAllocator<4>> Signals;
		WriteChangedFragments(Publications
			, [&State](const UScriptStruct* FragmentType)
			{
				FInstancedStruct* PendingValue = State.InitialFragmentValues.FindByPredicate(FStructTypeEqualOperator(FragmentType));
				return PendingValue != nullptr ? FStructView(FragmentType, PendingValue->GetMutableMemory()) : FStructView();
			}
			, Signals);

		// The build delivers them once the initial values are applied, as it does the signals Signal() queues.
		for (const FName SignalName : Signals)
		{
			State.InitializationSignals.AddUnique(SignalName);
		}
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}
}

void RemoveElements(TNotNull<verse::entity*> Entity, TConstArrayView<const UScriptStruct*> ElementTypes)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::RemoveElements);

	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr)
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	// Teardown in progress: the upcoming batched destroy drops the whole composition.
	// Only for a built entity - the destroy drops nothing from a pending composition, so suppressing the removal there
	// would leave the element in State.Composition for a later re-add.
	if (State.bPendingDestroy && State.IsLive())
	{
		return;
	}

	// MassEntity already created - remove all elements in a single archetype change
	if (State.IsLive())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			FMassArchetypeCompositionDescriptor Descriptor;
			for (const UScriptStruct* ElementType : ElementTypes)
			{
				Descriptor.Add(ElementType);
			}
			ApplyLiveMutation(EntitySubsystem->GetMutableEntityManager(), State.EntityHandle
				, [Descriptor = MoveTemp(Descriptor)](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
				{
					Manager.RemoveCompositionFromEntity(EntityHandle, Descriptor);
				});

			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Removed %d elements from '%ls' [%ls]"
				, ElementTypes.Num()
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));
		}
	}
	// Entity not created yet so we remove from the pending composition
	else if (State.IsAccumulating())
	{
		for (const UScriptStruct* ElementType : ElementTypes)
		{
			if (UE::Mass::IsA<FMassConstSharedFragment>(ElementType))
			{
				RemoveConstFragmentToShare(Entity, ElementType);
			}
			else if (UE::Mass::IsA<FMassFragment>(ElementType))
			{
				RemoveInitializationFragmentFromState(State, Entity, ElementType);
			}
			else
			{
				// Tags and other element types - remove from composition directly
				State.Composition.Remove(ElementType);
			}
		}
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}
}

/**
 * True when the live entity's const shared fragment of Desired's type exists and compares identical.
 * Central same-value absorption for SwapConstFragmentToShare: an unchanged-value swap would pay a chunk move,
 * broadcast spurious composition-changed notifications, and ensure-fail in FMassArchetypeData::SetSharedFragmentsData.
 */
static bool MatchesLiveConstSharedFragment(const FMassEntityManager& EntityManager, const FMassEntityHandle EntityHandle, const FInstancedStruct& Desired)
{
	// Manager-direct read: a full FMassEntityView additionally resolves the entity's in-chunk location, which a single lookup does not need.
	const FConstStructView CurrentFragment = EntityManager.GetConstSharedFragmentDataStruct(EntityHandle, Desired.GetScriptStruct());
	return CurrentFragment.GetMemory() != nullptr
		&& Desired.GetScriptStruct()->CompareScriptStruct(CurrentFragment.GetMemory(), Desired.GetMemory(), PPF_None);
}

bool SwapConstFragmentToShare(TNotNull<verse::entity*> Entity
	, FInstancedStruct&& DesiredSharedFragment
	, bool* bOutChanged
	, const EMassSharedFragmentSwapNotification Notification
	, const FName SignalOnChange)
{
	checkf(DesiredSharedFragment.IsValid(), TEXT("%hs expects a valid fragment"), __FUNCTION__);

	// Nothing changes on the failure returns; the applying paths below overwrite this.
	if (bOutChanged)
	{
		*bOutChanged = false;
	}

	FEntityMassState* StatePtr = GetOrCreateState(Entity);
	if (StatePtr == nullptr)
	{
		return false;
	}
	FEntityMassState& State = *StatePtr;

	// MassEntity already created
	if (State.IsLive())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			UMassSignalSubsystem* SignalSubsystem = SignalOnChange.IsNone() ? nullptr : UWorld::GetSubsystem<UMassSignalSubsystem>(Entity->GetWorld());
			if (bOutChanged)
			{
				*bOutChanged = true;
			}
			if (UE::SceneGraph::Private::bDeferWhileProcessing && EntityManager.RequiresDeferredCommands())
			{
				// Deferred while Mass is processing: the swap runs at the next command flush; the value is interned at execution time.
				// No same-value skip at call time - the live value is stale against commands already queued in this window.
				const UScriptStruct* FragmentType = DesiredSharedFragment.GetScriptStruct();
				PushLiveMutationCommand(EntityManager, State.EntityHandle
					, [Fragment = MoveTemp(DesiredSharedFragment), Notification, SignalOnChange, WeakSignalSubsystem = TWeakObjectPtr<UMassSignalSubsystem>(SignalSubsystem)]
						(FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
					{
						// Two changes queued in one window can produce identical values, making this swap a no-op by execution time - absorb it.
						if (MatchesLiveConstSharedFragment(Manager, EntityHandle, Fragment))
						{
							return;
						}
						// No result check: the swap cannot fail once the value is interned on the line below.
						Manager.SwapConstSharedFragmentForEntity(EntityHandle
							, Manager.GetOrCreateConstSharedFragment(*Fragment.GetScriptStruct(), Fragment.GetMemory())
							, Notification);

						if (UMassSignalSubsystem* Subsystem = WeakSignalSubsystem.Get())
						{
							Subsystem->SignalEntity(SignalOnChange, EntityHandle);
						}
					});

				UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Queued swap of const shared fragment '%ls' for '%ls' [%ls]"
					, *GetNameSafe(FragmentType)
					, *GetPathNameSafe(Entity)
					, *LexToString(State.EntityHandle));

				return true;
			}

			if (MatchesLiveConstSharedFragment(EntityManager, State.EntityHandle, DesiredSharedFragment))
			{
				UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Absorbed same-value swap of const shared fragment '%ls' for '%ls' [%ls]"
					, *GetNameSafe(DesiredSharedFragment.GetScriptStruct())
					, *GetPathNameSafe(Entity)
					, *LexToString(State.EntityHandle));
				if (bOutChanged)
				{
					*bOutChanged = false;
				}
				return true;
			}

			// Copied first: the swap broadcasts observers that can reenter SceneGraph teardown, freeing or replacing the state.
			const FMassEntityHandle EntityHandle = State.EntityHandle;
			const bool bResult = EntityManager.SwapConstSharedFragmentForEntity(EntityHandle
				, EntityManager.GetOrCreateConstSharedFragment(*DesiredSharedFragment.GetScriptStruct(), DesiredSharedFragment.GetMemory())
				, Notification);

			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "%ls const shared fragment '%ls' for '%ls' [%ls]"
				, bResult ? TEXT("Swapped") : TEXT("Failed to swap")
				, *GetNameSafe(DesiredSharedFragment.GetScriptStruct())
				, *GetPathNameSafe(Entity)
				, *LexToString(EntityHandle));

			if (bOutChanged)
			{
				*bOutChanged = bResult;
			}
			if (bResult && SignalSubsystem != nullptr)
			{
				SignalSubsystem->SignalEntity(SignalOnChange, EntityHandle);
			}
			return bResult;
		}
	}
	// Entity not created yet so we queue the fragment to add it when the entity is added to the scene
	else if (State.IsAccumulating())
	{
		const UScriptStruct* FragmentType = DesiredSharedFragment.GetScriptStruct();

		// The value the creation would use: the staged one, else the one an earlier interning pass or a previous incarnation's build left interned.
		// AddConstFragmentToShare appends without replacing and the interning pass lets the last entry of a type win, so the last one is matched.
		const int32 StagedIndex = State.ConstFragmentsToShare.FindLastByPredicate(FStructTypeEqualOperator(FragmentType));
		FInstancedStruct* StagedFragment = StagedIndex != INDEX_NONE ? &State.ConstFragmentsToShare[StagedIndex] : nullptr;
		const uint8* PendingMemory = nullptr;
		if (StagedFragment != nullptr)
		{
			PendingMemory = StagedFragment->GetMemory();
		}
		else if (const FConstSharedStruct* Interned = State.ConstSharedFragmentValues.GetConstSharedFragments().FindByPredicate(FStructTypeEqualOperator(FragmentType)))
		{
			PendingMemory = Interned->GetMemory();
		}

		const bool bChanged = PendingMemory == nullptr || !FragmentType->CompareScriptStruct(PendingMemory, DesiredSharedFragment.GetMemory(), PPF_None);
		if (bChanged)
		{
			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Replaced initial const shared fragment '%ls' for '%ls'"
				, *GetNameSafe(FragmentType)
				, *GetPathNameSafe(Entity));

			if (StagedFragment != nullptr)
			{
				*StagedFragment = MoveTemp(DesiredSharedFragment);
			}
			else
			{
				State.ConstFragmentsToShare.Add(MoveTemp(DesiredSharedFragment));
			}

			// The build delivers it once the entity is initialized, as it does the signals Signal() queues.
			if (!SignalOnChange.IsNone())
			{
				State.InitializationSignals.AddUnique(SignalOnChange);
			}
		}
		if (bOutChanged)
		{
			*bOutChanged = bChanged;
		}
		return true;
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}

	return false;
}

bool AddConstFragmentToShare(TNotNull<verse::entity*> Entity, FInstancedStruct&& DesiredSharedFragment)
{
	checkf(DesiredSharedFragment.IsValid(), TEXT("%hs expects a valid fragment"), __FUNCTION__);

	FEntityMassState* StatePtr = GetOrCreateState(Entity);
	if (StatePtr == nullptr)
	{
		return false;
	}
	FEntityMassState& State = *StatePtr;

	// MassEntity already created
	if (State.IsLive())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			if (UE::SceneGraph::Private::bDeferWhileProcessing && EntityManager.RequiresDeferredCommands())
			{
				// Deferred while Mass is processing: the add runs at the next command flush and is assumed to succeed.
				// The shared value is interned at execution time, on the game thread outside processing.
				const UScriptStruct* FragmentType = DesiredSharedFragment.GetScriptStruct();
				PushLiveMutationCommand(EntityManager, State.EntityHandle
					, [Fragment = MoveTemp(DesiredSharedFragment)](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
					{
						// Fails when the entity already carries the type with a different value (changing shared fragment values is not supported).
						if (!Manager.AddConstSharedFragmentToEntity(EntityHandle
							, Manager.GetOrCreateConstSharedFragment(*Fragment.GetScriptStruct(), Fragment.GetMemory())))
						{
							UE_LOGF(LogSceneGraphMass, Warning, "Deferred add of const shared fragment '%ls' failed at flush [%ls]"
								, *GetNameSafe(Fragment.GetScriptStruct()), *LexToString(EntityHandle));
						}
					});

				UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Queued add of const shared fragment '%ls' to '%ls' [%ls]"
					, *GetNameSafe(FragmentType)
					, *GetPathNameSafe(Entity)
					, *LexToString(State.EntityHandle));

				return true;
			}

			const bool bResult = EntityManager.AddConstSharedFragmentToEntity(State.EntityHandle
						, EntityManager.GetOrCreateConstSharedFragment(*DesiredSharedFragment.GetScriptStruct(), DesiredSharedFragment.GetMemory()));

			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "%ls const shared fragment '%ls' to '%ls' [%ls]"
				, bResult ? TEXT("Added") : TEXT("Failed to add")
				, *GetNameSafe(DesiredSharedFragment.GetScriptStruct())
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));

			return bResult;
		}
	}
	// Entity not created yet so we queue the fragment to add it when the entity is added to the scene
	else if (State.IsAccumulating())
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Added initialization const shared fragment '%ls' for '%ls'"
			, *GetNameSafe(DesiredSharedFragment.GetScriptStruct())
			, *GetPathNameSafe(Entity));

		State.ConstFragmentsToShare.Add(MoveTemp(DesiredSharedFragment));
		return true;
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}

	return false;
}

bool RemoveConstFragmentToShare(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> FragmentType)
{
	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr)
	{
		return false;
	}
	FEntityMassState& State = *StatePtr;

	// Teardown in progress: the upcoming batched destroy drops the whole composition, shared values included.
	// Only for a built entity - the destroy drops nothing from a pending composition, so suppressing the removal there
	// would leave the element in State.Composition for a later re-add.
	// Returns true without removing anything, per this API's documented contract that the bool is optimistic and must not be branched on.
	if (State.bPendingDestroy && State.IsLive())
	{
		return true;
	}

	// MassEntity already created
	if (State.IsLive())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			if (UE::SceneGraph::Private::bDeferWhileProcessing && EntityManager.RequiresDeferredCommands())
			{
				// Deferred while Mass is processing: the removal runs at the next command flush and is assumed to succeed.
				PushLiveMutationCommand(EntityManager, State.EntityHandle
					, [RemovedType = &*FragmentType](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
					{
						// False is a normal outcome (the fragment simply was not present); log it since the caller already reported true.
						if (!Manager.RemoveConstSharedFragmentFromEntity(EntityHandle, RemovedType))
						{
							UE_LOGF(LogSceneGraphMass, Verbose, "Deferred removal of const shared fragment '%ls' removed nothing at flush [%ls]"
								, *GetNameSafe(RemovedType), *LexToString(EntityHandle));
						}
					});

				UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Queued removal of const shared fragment '%ls' from '%ls' [%ls]"
					, *GetNameSafe(FragmentType)
					, *GetPathNameSafe(Entity)
					, *LexToString(State.EntityHandle));

				return true;
			}

			const bool bResult = EntityManager.RemoveConstSharedFragmentFromEntity(State.EntityHandle, FragmentType);

			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "%ls const shared fragment '%ls' from '%ls' [%ls]"
				, bResult ? TEXT("Removed") : TEXT("Failed to remove")
				, *GetNameSafe(FragmentType)
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));

			return bResult;
		}
	}
	// Entity not created yet so we remove the fragment if it was queued
	else if (State.IsAccumulating())
	{
		// Every staged entry of the type goes, and the others keep their order.
		// The build keeps the last entry of a type.
		const bool bRemovedStaged = State.ConstFragmentsToShare.RemoveAll(FStructTypeEqualOperator(FragmentType)) > 0;
		if (bRemovedStaged)
		{
			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Removed initialization const shared fragment '%ls' from '%ls'"
				, *GetNameSafe(FragmentType)
				, *GetPathNameSafe(Entity));
		}

		// Also strip an already-interned instance (interned by an earlier flush pass or kept from a previous incarnation's build), or the upcoming build re-adds the removed fragment.
		bool bRemovedInterned = false;
		if (State.Composition.Contains(FragmentType))
		{
			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "Removed interned const shared fragment '%ls' from '%ls'", *GetNameSafe(FragmentType), *GetPathNameSafe(Entity));

			FMassElementBitSet FragmentTypeBitSet;
			FragmentTypeBitSet.Add(FragmentType);
			State.Composition.Remove(FragmentType);
			State.ConstSharedFragmentValues.Remove(FragmentTypeBitSet);
			bRemovedInterned = true;
		}
		return bRemovedStaged || bRemovedInterned;
	}
	else
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
			, "%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)"
			, __FUNCTION__);
	}

	return false;
}

void Signal(TNotNull<const verse::entity*> Entity, FName SignalName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::Signal);

	// Accumulating admits component-initialization signals (raised before the entity requests its Mass creation), queued below like any other pre-creation contribution.
	// The handle fallback admits the mid-sync-build window: while the creation observers run, the state reads
	// Consumed with the handle set and the entity built.
	// Legacy assigned the handle only after the build, so it dropped those signals;
	// with the up-front reservation they are queued for post-initialization delivery below.
	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr || (!StatePtr->IsLive() && !StatePtr->IsAccumulating() && !StatePtr->EntityHandle.IsSet()))
	{
		UE_CVLOG_UELOGF(UE::SceneGraph::Private::ShouldCreateMassEntity(), Entity, LogSceneGraphMass, Error,
			"%hs: Failed - Called before the Mass entity gets created (or after it got destroyed)", __FUNCTION__);
		return;
	}

	if (!SignalName.IsValid())
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Error, "%hs: Entity[%ls] Failed - Invalid signal", __FUNCTION__, *StatePtr->EntityHandle.DebugGetDescription());
		return;
	}

	// The entity is not built yet: creation has not been requested (Accumulating), a build is queued (BuildPending),
	// or a synchronous build is mid-creation-observers higher up this call stack (Consumed with the handle set).
	// Queue the signal with the initialization signals the build emits after applying the initial values and
	// sparse elements, so listeners observe a fully initialized entity on every path.
	// The build owns these signals rather than the deferred-broadcast path below: they die with a canceled
	// build (the pushed lambda only drops them through its built-check) and stay correct if the deferral CVar
	// is flipped off while a build is pending.
	if (!StatePtr->IsLive())
	{
		StatePtr->InitializationSignals.Add(SignalName);

		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "%hs: Entity[%ls] Queued signal '%ls' until the build completes"
			, __FUNCTION__, *StatePtr->EntityHandle.DebugGetDescription(), *SignalName.ToString());
		return;
	}

	UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(Entity->GetWorld());
	if (SignalSubsystem == nullptr)
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Error, "%hs: Failed - MassSignalSubsystem is missing", __FUNCTION__);
		return;
	}

	// SignalEntity broadcasts to the bound delegates in this call stack: while Mass is processing, defer the
	// broadcast to the command flush so listeners doing synchronous Mass mutations stay out of the processing window.
	if (UE::SceneGraph::Private::bDeferWhileProcessing)
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
			if (EntityManager.RequiresDeferredCommands())
			{
				PushLiveMutationCommand(EntityManager, StatePtr->EntityHandle
					, [WeakSignalSubsystem = TWeakObjectPtr<UMassSignalSubsystem>(SignalSubsystem), SignalName]
						(FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
					{
						if (UMassSignalSubsystem* Subsystem = WeakSignalSubsystem.Get())
						{
							Subsystem->SignalEntity(SignalName, EntityHandle);
						}
					});

				UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "%hs: Entity[%ls] Queued signal '%ls' until the command flush"
					, __FUNCTION__, *StatePtr->EntityHandle.DebugGetDescription(), *SignalName.ToString());
				return;
			}
		}
	}

	SignalSubsystem->SignalEntity(SignalName, StatePtr->EntityHandle);
}

void MarkTransformDirty(TNotNull<const verse::entity*> Entity, const FTransform& NewGlobalTransform)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::MarkTransformDirty);
	check(IsInGameThread());

	// Rollback / A-B measurement path: reproduce the legacy immediate per-entity publication (fragment write + per-entity signal).
	// Manager-direct access; a per-call FMassEntityView would also resolve the entity's in-chunk location.
	if (!UE::SceneGraph::Private::bDeferTransformPublication)
	{
		FEntityMassState* StatePtr = GetState(Entity);
		if (StatePtr == nullptr)
		{
			return;
		}

		if (StatePtr->IsLive())
		{
			if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
			{
				FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
				// IsEntityBuilt guards the check(CurrentArchetype) in GetFragmentDataPtr should the aggregator's live state ever disagree with the manager's.
				if (EntityManager.IsEntityValid(StatePtr->EntityHandle) && EntityManager.IsEntityBuilt(StatePtr->EntityHandle))
				{
					if (FTransformFragment* Fragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(StatePtr->EntityHandle))
					{
						Fragment->SetTransform(NewGlobalTransform);
						Signal(Entity, UE::Mass::Signals::TransformChanged);
					}
				}
			}
		}

		// An entry queued before a runtime flip of the CVar keeps flushing;
		// keep its recorded value fresh so the flush republishes this transform instead of the stale one captured before the flip.
		if (StatePtr->bTransformDirty)
		{
			StatePtr->PendingTransform = NewGlobalTransform;
		}
		return;
	}

	// IsLive() rather than EntityHandle.IsSet(): a handle reserved for a deferred build is set but has no archetype yet, so the flush's GetFragmentDataPtr would assert on it.
	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr || !StatePtr->IsLive())
	{
		// Redirect the update into the composition the pending build applies,
		// so the build publishes the latest transform rather than the one captured at initialization.
		if (StatePtr != nullptr && StatePtr->IsAccumulating())
		{
			if (FInstancedStruct* InitialTransform = StatePtr->InitialFragmentValues.FindByPredicate(FStructTypeEqualOperator(FTransformFragment::StaticStruct())))
			{
				InitialTransform->GetMutable<FTransformFragment>().SetTransform(NewGlobalTransform);
			}
			else
			{
				UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose
					, "%hs: dropping the transform - the pending composition carries no FTransformFragment to update"
					, __FUNCTION__);
			}
		}
		return;
	}

	StatePtr->PendingTransform = NewGlobalTransform;
	if (!StatePtr->bTransformDirty)
	{
		UWorld* World = Entity->GetWorld();
		USceneGraphMassSubsystem* Subsystem = World != nullptr ? UWorld::GetSubsystem<USceneGraphMassSubsystem>(World) : nullptr;
		FSceneGraphMassTransformQueue* Queue = Subsystem != nullptr ? &Subsystem->GetTransformQueue() : nullptr;
		if (Queue == nullptr || !Queue->PublicationNode.IsConnected() || World->bIsTearingDown)
		{
			// Without a live publication node (no subsystem, failed phase registration, tearing-down world)
			// a queued entry would never flush and its dirty flag would silence the entity forever.
			return;
		}

		StatePtr->bTransformDirty = true;
		Queue->Entries.Add({Entity, StatePtr->EntityHandle});
	}
}

// Consumes every queued entry whose dirty flag this flush owns and hands it to Consume(State, EntityHandle), then empties the queue.
// The dirty flag is only cleared when the entry's handle matches the live state:
// a mismatch means the mark belonged to a previous Mass incarnation of the entity, whose re-creation queued a separate entry carrying the fresh handle.
// Every skip below leaves the flag to whoever owns it now - a freed state, or the newer entry - so none of them may clear it here.
template <typename TConsumeFunc>
static void ConsumeDirtyTransformEntries(FSceneGraphMassTransformQueue& Queue, TConsumeFunc&& Consume)
{
	for (const FSceneGraphMassTransformQueue::FEntry& Entry : Queue.Entries)
	{
		const verse::entity* Entity = Entry.Entity.Get();
		if (Entity == nullptr)
		{
			continue;
		}

		FEntityMassState* StatePtr = GetState(Entity);
		if (StatePtr == nullptr || !StatePtr->bTransformDirty || StatePtr->EntityHandle != Entry.EntityHandle)
		{
			continue;
		}
		StatePtr->bTransformDirty = false;

		Consume(*StatePtr, Entry.EntityHandle);
	}
	Queue.Entries.Reset();
}

// Publishes the queue through one deferred command executed at the entity manager's own command flush,
// which still precedes the TransformChanged consumers in later phases of the same frame.
static void PublishTransformsThroughDeferredCommand(TNotNull<UWorld*> World, FSceneGraphMassTransformQueue& Queue, FMassEntityManager& EntityManager)
{
	struct FPendingPublication
	{
		FMassEntityHandle EntityHandle;
		FTransform Transform;
	};
	TArray<FPendingPublication> Publications;
	Publications.Reserve(Queue.Entries.Num());
	ConsumeDirtyTransformEntries(Queue, [&Publications](const FEntityMassState& State, const FMassEntityHandle EntityHandle)
	{
		Publications.Add({EntityHandle, State.PendingTransform});
	});
	if (Publications.IsEmpty())
	{
		return;
	}

	EntityManager.Defer().PushCommand<FMassDeferredSetCommand>(
		[WeakWorld = TWeakObjectPtr<const UWorld>(World), Publications = MoveTemp(Publications)](FMassEntityManager& Manager)
		{
			TArray<FMassEntityHandle> EntitiesToSignal;
			EntitiesToSignal.Reserve(Publications.Num());
			for (const FPendingPublication& Publication : Publications)
			{
				// Re-validated at execution: the entity may have been destroyed between push and flush.
				if (!Manager.IsEntityValid(Publication.EntityHandle) || !Manager.IsEntityBuilt(Publication.EntityHandle))
				{
					continue;
				}
				if (FTransformFragment* Fragment = Manager.GetFragmentDataPtr<FTransformFragment>(Publication.EntityHandle))
				{
					Fragment->SetTransform(Publication.Transform);
					EntitiesToSignal.Add(Publication.EntityHandle);
				}
			}
			if (!EntitiesToSignal.IsEmpty())
			{
				const UWorld* PinnedWorld = WeakWorld.Get();
				if (UMassSignalSubsystem* SignalSubsystem = PinnedWorld ? UWorld::GetSubsystem<UMassSignalSubsystem>(PinnedWorld) : nullptr)
				{
					SignalSubsystem->SignalEntities(UE::Mass::Signals::TransformChanged, EntitiesToSignal);
				}
			}
		});
}

// The PrePhysics execution phase node (see USceneGraphMassSubsystem::Initialize) publishes for the simulation consumers.
// USceneGraphTransformPublicationProcessor publishes from the Setup stage of the Mass end-of-frame pass, for the render-state processors of its Apply stage.
// Within TG_PrePhysics nothing orders this node against the Mass PrePhysics phase tick function; the deferred-command fallback below covers an overlap.
// The presentation processor always runs inside processing, so its publication always takes that fallback and lands at the Setup stage's end flush.
// Alternatives deliberately not taken: a SyncWorldToMass translator processor (writes during processing, solver-dependent visibility)
// and the EndFrame phase (race-free but consumed a frame late).
static void FlushWorldQueue(TNotNull<UWorld*> World, FSceneGraphMassTransformQueue& Queue)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::FlushDirtyTransforms);
	check(IsInGameThread());

	if (Queue.Entries.IsEmpty())
	{
		// The node runs every phase pass by design; an idle world exits here.
		return;
	}

	UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
	if (EntitySubsystem == nullptr)
	{
		// No entity manager to write to (the world is tearing down): drop the pending publications, releasing the dirty flags they hold.
		ReleaseDirtyTransformEntries(Queue);
		return;
	}

	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
	if (EntityManager.IsProcessing())
	{
		// Direct fragment writes here would race the processors, and with parallel phase execution (mass.FullyParallel) the processing window overlaps this node every frame,
		// so there is no later non-processing pass to wait for: publish through a deferred command instead.
		PublishTransformsThroughDeferredCommand(World, Queue, EntityManager);
		return;
	}
	Queue.EntitiesToSignal.Reset();

	ConsumeDirtyTransformEntries(Queue, [&Queue, &EntityManager](const FEntityMassState& State, const FMassEntityHandle EntityHandle)
	{
		// IsEntityBuilt guards the check(CurrentArchetype) in GetFragmentDataPtr should the aggregator's live state ever disagree with the manager's.
		if (!EntityManager.IsEntityValid(EntityHandle) || !EntityManager.IsEntityBuilt(EntityHandle))
		{
			return;
		}

		if (FTransformFragment* Fragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(EntityHandle))
		{
			Fragment->SetTransform(State.PendingTransform);
			Queue.EntitiesToSignal.Add(EntityHandle);
		}
	});

	// Broadcast from a local: SignalEntities delivers inline, so a listener re-entering the flush would otherwise reset and refill the very array this call is iterating.
	if (!Queue.EntitiesToSignal.IsEmpty())
	{
		if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(World))
		{
			TArray<FMassEntityHandle> EntitiesToSignal = MoveTemp(Queue.EntitiesToSignal);
			SignalSubsystem->SignalEntities(UE::Mass::Signals::TransformChanged, EntitiesToSignal);
		}
		else
		{
			Queue.EntitiesToSignal.Reset();
		}
	}
}

void FlushDirtyTransforms(TNotNull<UWorld*> World)
{
	check(IsInGameThread());

	if (USceneGraphMassSubsystem* Subsystem = UWorld::GetSubsystem<USceneGraphMassSubsystem>(World))
	{
		FlushWorldQueue(World, Subsystem->GetTransformQueue());
	}
}

// How far from where it is simulated the world's replicated movement handler presents Entity.
// Returns false, leaving OutFragment as it was, when the entity is presented where it is simulated.
// bSkipReevaluation measures from the transform as it stands once the handler answered, with no reevaluation of its own.
static bool TryBuildRenderOffset(const TNotNull<const verse::entity*> Entity, FMassRenderOffsetFragment& OutFragment, const bool bSkipReevaluation = false)
{
	const verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>();
	const UWorld* World = TransformComponent != nullptr ? TransformComponent->GetWorld() : nullptr;
	const IReplicatedMovementHandler* MovementHandler = World != nullptr ? World->GetReplicatedMovementHandler() : nullptr;
	FTransform RenderTransform;
	if (MovementHandler == nullptr || !MovementHandler->GetRenderTransform(TransformComponent, RenderTransform))
	{
		return false;
	}

	const FTransform SimulatedTransform = bSkipReevaluation ? TransformComponent->GetGlobalFTransformDirect() : TransformComponent->GetGlobalFTransformUntracked();
	// The scale is compared exactly: a scale that crosses zero by less than a tolerance still mirrors what is presented.
	if (RenderTransform.Equals(SimulatedTransform) && RenderTransform.GetScale3D() == SimulatedTransform.GetScale3D())
	{
		return false;
	}

	// The offset as UE::MassEngine::RenderPose::GetRenderTransform composes it.
	// It is a world translation, a rotation about the simulated pose, and a scale added to it.
	OutFragment.Translation = RenderTransform.GetLocation() - SimulatedTransform.GetLocation();
	OutFragment.Rotation = (RenderTransform.GetRotation() * SimulatedTransform.GetRotation().Inverse()).GetNormalized();
	OutFragment.Scale = RenderTransform.GetScale3D() - SimulatedTransform.GetScale3D();
	return true;
}

// The world's transform queue, or null when nothing will flush it.
static FSceneGraphMassTransformQueue* FindTransformQueue(const TNotNull<const verse::entity*> Entity)
{
	UWorld* World = Entity->GetWorld();
	USceneGraphMassSubsystem* Subsystem = World != nullptr ? UWorld::GetSubsystem<USceneGraphMassSubsystem>(World) : nullptr;
	return (Subsystem != nullptr && !World->bIsTearingDown) ? &Subsystem->GetTransformQueue() : nullptr;
}

// Puts the render offset of an entity that is not built yet in its pending composition, in place of the one it held.
// Whatever presents the entity is created from it.
// Returns whether the entity is presented away from where it is simulated.
static bool StagePendingRenderOffset(const TNotNull<const verse::entity*> Entity, FEntityMassState& State, const bool bSkipReevaluation)
{
	// A composition that outlived an earlier Mass entity can still hold the offset that entity was built with.
	if (State.Composition.Contains(FMassRenderOffsetFragment::StaticStruct()))
	{
		RemoveInitializationFragmentFromState(State, Entity, FMassRenderOffsetFragment::StaticStruct());
	}

	FMassRenderOffsetFragment Fragment;
	State.bRenderOffsetStaged = TryBuildRenderOffset(Entity, Fragment, bSkipReevaluation);
	if (State.bRenderOffsetStaged)
	{
		AddInitializationFragmentToState(State, Entity, FConstStructView::Make(Fragment));
	}
	return State.bRenderOffsetStaged;
}

// Marks Entity in Queue, the transform queue of its world, which has a replicated movement handler.
static void MarkRenderOffsetDirtyInQueue(const TNotNull<const verse::entity*> Entity, FSceneGraphMassTransformQueue& Queue)
{
	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr || StatePtr->bRenderOffsetDirty)
	{
		return;
	}
	if (StatePtr->IsLive() && StatePtr->bRenderOffsetStaged)
	{
		// An entity that carries an offset is asked on every pass, so it is not queued.
		// The count stands for the entry: a flush is due, and offset work is in flight for what follows the entity.
		Queue.KeepRenderOffsetCarried();
		return;
	}
	StatePtr->bRenderOffsetDirty = true;
	Queue.QueueRenderOffset({Entity, StatePtr->EntityHandle});
}

void MarkRenderOffsetDirty(const TNotNull<const verse::entity*> Entity)
{
	check(IsInGameThread());

	// Only a replicated movement handler presents an entity away from where it is simulated, so a world without one has nothing to evaluate.
	const UWorld* World = Entity->GetWorld();
	if (World == nullptr || World->GetReplicatedMovementHandler() == nullptr)
	{
		return;
	}

	if (FSceneGraphMassTransformQueue* Queue = FindTransformQueue(Entity))
	{
		MarkRenderOffsetDirtyInQueue(Entity, *Queue);
	}
}

void MarkRenderOffsetDirtyIfOriginParentHasOffset(const TNotNull<const verse::entity*> Entity, const verse::transform_component* const OriginParentTransform)
{
	check(IsInGameThread());

	// A world with no replicated movement handler stops here, before anything is looked up.
	const UWorld* World = Entity->GetWorld();
	if (World == nullptr || World->GetReplicatedMovementHandler() == nullptr)
	{
		return;
	}

	// A world with no render offset queued or carried stops here.
	FSceneGraphMassTransformQueue* Queue = FindTransformQueue(Entity);
	if (Queue == nullptr || !Queue->HasRenderOffsetWork())
	{
		return;
	}

	// An entity is presented away by its own offset, which its own render signal marks, or by the offset of its parent or origin.
	// Its parent or origin is reevaluated first, so that one was marked, or carries its offset, by the time this runs.
	const verse::entity* OriginParentOwner = OriginParentTransform != nullptr ? OriginParentTransform->GetEntity() : nullptr;
	if (OriginParentOwner == nullptr)
	{
		return;
	}

	// A parent or origin with no Mass state cannot tell, so the entity is evaluated.
	const FEntityMassState* OriginParentState = GetState(OriginParentOwner);
	if (OriginParentState != nullptr && !OriginParentState->bRenderOffsetDirty && !OriginParentState->bRenderOffsetStaged)
	{
		return;
	}
	MarkRenderOffsetDirtyInQueue(Entity, *Queue);
}

void FlushRenderOffsets(FMassEntityManager& EntityManager, FMassExecutionContext& Context, FMassEntityQuery& CarriedQuery)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::FlushRenderOffsets);
	check(IsInGameThread());

	UWorld* World = Context.GetWorld();
	USceneGraphMassSubsystem* Subsystem = World != nullptr ? UWorld::GetSubsystem<USceneGraphMassSubsystem>(World) : nullptr;
	if (Subsystem == nullptr)
	{
		return;
	}
	FSceneGraphMassTransformQueue& Queue = Subsystem->GetTransformQueue();

	struct FPendingAdd
	{
		FMassEntityHandle EntityHandle;
		FMassRenderOffsetFragment Fragment;
	};
	TArray<FPendingAdd> Adds;
	TArray<FMassEntityHandle> Removes;
	TArray<FMassEntityHandle> Changes;
	int32 NumCarried = 0;

	// The entities that carry an offset: a world that presents every entity where it is simulated has none, and the loop visits nothing.
	CarriedQuery.ForEachEntityChunk(Context, [World, &Removes, &Changes, &NumCarried](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FVerseEntityFragment> VerseEntities = ChunkContext.GetFragmentView<FVerseEntityFragment>();
		const TArrayView<FMassRenderOffsetFragment> Offsets = ChunkContext.GetMutableFragmentView<FMassRenderOffsetFragment>();
		for (FMassExecutionContext::FEntityIterator EntityIt = ChunkContext.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const verse::entity* Entity = Cast<verse::entity>(VerseEntities[EntityIt].GetEntity());
			if (Entity == nullptr || Entity->GetWorld() != World)
			{
				// The SceneGraph entity is gone or left this world, and this Mass entity goes with it.
				continue;
			}

			FMassRenderOffsetFragment Fragment;
			if (TryBuildRenderOffset(Entity, Fragment))
			{
				++NumCarried;
				// An offset that did not change is not published again, so a held offset costs no write and no signal.
				FMassRenderOffsetFragment& Published = Offsets[EntityIt];
				if (!Published.Translation.Equals(Fragment.Translation) || !Published.Rotation.Equals(Fragment.Rotation) || Published.Scale != Fragment.Scale)
				{
					Published = Fragment;
					Changes.Add(ChunkContext.GetEntity(EntityIt));
				}
				continue;
			}

			// Presented where it is simulated again: the fragment goes.
			const FMassEntityHandle EntityHandle = ChunkContext.GetEntity(EntityIt);
			Removes.Add(EntityHandle);
			if (FEntityMassState* StatePtr = GetState(Entity); StatePtr != nullptr && StatePtr->EntityHandle == EntityHandle)
			{
				StatePtr->bRenderOffsetStaged = false;
			}
		}
	});

	// An evaluation can reevaluate a transform, which can queue more entities, so the entries are taken out first.
	FSceneGraphMassTransformQueue::FRenderOffsetFlush OffsetFlush(Queue);
	for (const FSceneGraphMassTransformQueue::FEntry& Entry : OffsetFlush.GetEntries())
	{
		const verse::entity* Entity = Entry.Entity.Get();
		// An entity that moved to another world is evaluated there: its flag and its Mass entity belong to that world.
		const UWorld* EntityWorld = Entity ? Entity->GetWorld() : nullptr;
		FEntityMassState* StatePtr = (Entity && (EntityWorld == nullptr || EntityWorld == World)) ? GetState(Entity) : nullptr;
		if (StatePtr == nullptr || !StatePtr->bRenderOffsetDirty || !OwnsRenderOffsetMark(*StatePtr, Entry))
		{
			continue;
		}
		StatePtr->bRenderOffsetDirty = false;
		if (StatePtr->bPendingDestroy)
		{
			continue;
		}

		if (StatePtr->IsLive())
		{
			// An entity that carries an offset was asked above.
			FMassRenderOffsetFragment Fragment;
			if (!StatePtr->bRenderOffsetStaged && TryBuildRenderOffset(Entity, Fragment))
			{
				StatePtr->bRenderOffsetStaged = true;
				Adds.Add({StatePtr->EntityHandle, Fragment});
			}
		}
		else if (StatePtr->IsAccumulating())
		{
			StagePendingRenderOffset(Entity, *StatePtr, /*bSkipReevaluation*/ false);
		}
	}
	OffsetFlush.Finish(NumCarried + Adds.Num());

	if (Adds.IsEmpty() && Removes.IsEmpty() && Changes.IsEmpty())
	{
		return;
	}

	// Mass is processing: the fragments to add and to remove, and the signal, go through one command that the end flush of the stage lands.
	EntityManager.Defer().PushCommand<FMassDeferredChangeCompositionCommand>(
		[WeakWorld = TWeakObjectPtr<const UWorld>(World), Adds = MoveTemp(Adds), Removes = MoveTemp(Removes), Changes = MoveTemp(Changes)](FMassEntityManager& Manager)
		{
			TArray<FMassEntityHandle> EntitiesToSignal;
			EntitiesToSignal.Reserve(Adds.Num() + Removes.Num() + Changes.Num());
			// Re-validated at execution: an entity may have been destroyed between push and flush.
			const auto IsBuilt = [&Manager](const FMassEntityHandle EntityHandle)
			{
				return Manager.IsEntityValid(EntityHandle) && Manager.IsEntityBuilt(EntityHandle);
			};
			for (const FMassEntityHandle EntityHandle : Changes)
			{
				if (IsBuilt(EntityHandle))
				{
					EntitiesToSignal.Add(EntityHandle);
				}
			}
			for (const FMassEntityHandle EntityHandle : Removes)
			{
				if (IsBuilt(EntityHandle))
				{
					Manager.RemoveFragmentFromEntity(EntityHandle, FMassRenderOffsetFragment::StaticStruct());
					EntitiesToSignal.Add(EntityHandle);
				}
			}
			for (const FPendingAdd& Add : Adds)
			{
				if (IsBuilt(Add.EntityHandle))
				{
					const FConstStructView FragmentView = FConstStructView::Make(Add.Fragment);
					Manager.AddFragmentInstanceListToEntity(Add.EntityHandle, TConstArrayView<FConstStructView>(&FragmentView, 1));
					EntitiesToSignal.Add(Add.EntityHandle);
				}
			}
			if (!EntitiesToSignal.IsEmpty())
			{
				const UWorld* PinnedWorld = WeakWorld.Get();
				if (UMassSignalSubsystem* SignalSubsystem = PinnedWorld ? UWorld::GetSubsystem<UMassSignalSubsystem>(PinnedWorld) : nullptr)
				{
					SignalSubsystem->SignalEntities(UE::Mass::Signals::RenderTransformChanged, EntitiesToSignal);
				}
			}
		});
}

// Puts the render offset of an entity about to be built in its pending composition.
static void StageInitialRenderOffset(const TNotNull<const verse::entity*> Entity, FEntityMassState& State)
{
	// A build does not reevaluate the transform itself: the offset is measured from the pose the handler leaves.
	if (StagePendingRenderOffset(Entity, State, /*bSkipReevaluation*/ true))
	{
		if (FSceneGraphMassTransformQueue* Queue = FindTransformQueue(Entity))
		{
			Queue->AddCarriedRenderOffset();
		}
	}
}

// Puts the pose the transform of an entity about to be built has now in its pending FTransformFragment.
// A transform that changed since the entity was initialized was not published: its component was not in the scene.
static void RefreshPendingTransform(const TNotNull<const verse::entity*> Entity, FEntityMassState& State)
{
	if (const verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>())
	{
		if (FInstancedStruct* PendingTransform = State.InitialFragmentValues.FindByPredicate(FStructTypeEqualOperator(FTransformFragment::StaticStruct())))
		{
			PendingTransform->GetMutable<FTransformFragment>().SetTransform(TransformComponent->GetGlobalFTransformDirect());
		}
	}
}

FMassEntityView GetEntityView(TNotNull<const verse::entity*> Entity)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::GetEntityView);

	const FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr || !StatePtr->IsLive())
	{
		// Intentionally not reporting an error since caller should test the validity of the view before using it.
		// Also unset while a deferred build is pending: constructing a view on a reserved-but-unbuilt handle asserts.
		return {};
	}

	const UMassEntitySubsystem* MassEntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld());
	if (MassEntitySubsystem == nullptr)
	{
		UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Error, "%hs: Failed - MassEntitySubsystem is missing", __FUNCTION__);
		return {};
	}

	// Temporarily disabled pending fix.
	// The per-frame transform publication no longer goes through here (see MarkTransformDirty); re-enable once the remaining callers are audited.
	// ensureMsgf(MassEntitySubsystem->GetEntityManager().IsProcessing() == false, TEXT("Hitting this ensure indicates that we need to replace this approach to update fragment values."));
	return FMassEntityView::TryMakeView(MassEntitySubsystem->GetEntityManager(), StatePtr->EntityHandle);
}

//~ Lifecycle hooks, invoked by verse::entity ---------------------------------------------------

// Interns the state's pending const-shared structs into its shared fragment values and sorts them, making the values ready for chunk selection and grouping by value
// (GetOrCreateConstSharedFragment dedupes by value, so equal values compare and hash as the same interned instance once every batch member went through here).
static void InternConstFragmentsToShare(FMassEntityManager& EntityManager, const TNotNull<verse::entity*> Entity, FEntityMassState& State)
{
	for (const FInstancedStruct& Struct : State.ConstFragmentsToShare)
	{
		const UScriptStruct* ScriptStruct = Struct.GetScriptStruct();
		if (ScriptStruct == nullptr)
		{
			continue;
		}

		FConstSharedStruct Interned = EntityManager.GetOrCreateConstSharedFragment(*ScriptStruct, Struct.GetMemory());
		RecordInternedConstSharedFragment(State, Entity, Interned);
	}
	State.ConstFragmentsToShare.Reset();

	State.ConstSharedFragmentValues.Sort();
}

/**
 * A validated member of a reserved-entity build: entity and state resolved, with the state owning the handle (BuildPending, matching generation).
 * The State pointer is only trusted until the creation observers run; the build re-resolves it afterwards.
 */
struct FCreationBuildRequest
{
	verse::entity* Entity = nullptr;
	FEntityMassState* State = nullptr;
	FMassEntityHandle EntityHandle;
	uint32 BuildGeneration = 0;
};

// Finalizes a freshly built group member whose pending state no longer matches the group archetype:
// the group's own creation observers contributed to (or removed from) the member between the batched create and its finalize, while the state still read BuildPending.
// Values the built archetype can hold apply directly; the difference goes through the same synchronous mutation APIs a live contribution would use.
static void ReconcileMutatedGroupMember(FMassEntityManager& EntityManager
	, const TNotNull<verse::entity*> Entity
	, FEntityMassState& State
	, const FMassElementBitSet& GroupComposition
	, const FMassEntityHandle EntityHandle)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::ReconcileMutatedGroupMember);

	const FMassElementBitSet& AllSparseElements = FMassElementBitSet::GetAllSparseElements();

	// Everything the reconcile needs is read (or moved) out of the state BEFORE the first mutation below:
	// the mutations broadcast observers that can reenter SceneGraph teardown, freeing or replacing the state, so the bound reference dangles past the first broadcast.
	// Values whose type the built archetype lacks ride with the composition add below instead.
	// Sparse-typed values stay on the direct path: SetEntityFragmentValues handles sparse storage itself.
	TArray<FInstancedStruct> ArchetypeValues;
	TArray<FInstancedStruct> AddedValues;
	for (const FInstancedStruct& Value : State.InitialFragmentValues)
	{
		const bool bArchetypeHeld = GroupComposition.Contains(Value.GetScriptStruct()) || AllSparseElements.Contains(Value.GetScriptStruct());
		(bArchetypeHeld ? ArchetypeValues : AddedValues).Add(Value);
	}
	const FMassElementBitSet SparseComposition = State.Composition.GetOverlap(AllSparseElements);
	const FMassElementBitSet NonSparseComposition = State.Composition.AndNot(AllSparseElements);
	const FMassElementBitSet RemovedComposition = GroupComposition.AndNot(NonSparseComposition);
	const TArray<FInstancedStruct> ConstFragmentsToShare = MoveTemp(State.ConstFragmentsToShare);

	EntityManager.SetEntityFragmentValues(EntityHandle, ArchetypeValues);
	if (!SparseComposition.IsEmpty())
	{
		EntityManager.AddSparseElementsToEntity(EntityHandle, SparseComposition);
	}

	// Removal first, while the subset property is provable (the entity composition is still exactly the group archetype):
	// the adds below broadcast observers that could shrink the composition and turn a later removal into phantom Remove notifications.
	if (!RemovedComposition.IsEmpty())
	{
		EntityManager.RemoveCompositionFromEntity(EntityHandle, FMassArchetypeCompositionDescriptor(RemovedComposition));
	}

	if (!AddedValues.IsEmpty())
	{
		EntityManager.AddFragmentInstanceListToEntity(EntityHandle, AddedValues);
	}

	// Valueless additions (tags, fragment types without an initial value); non-sparse only, the sparse pass above already covers sparse bits.
	// _GetDelta subtracts what the entity already holds and rewrites the descriptor into the actually-added delta - the local is scratch from there on.
	FMassArchetypeCompositionDescriptor AddedComposition(NonSparseComposition.AndNot(GroupComposition));
	if (!AddedComposition.IsEmpty())
	{
		EntityManager.AddCompositionToEntity_GetDelta(EntityHandle, AddedComposition);
	}

	// Const-shared values queued after the flush's interning pass (adds or swaps) land through the live swap, which adds when the type is absent and cannot fail on a value change.
	for (const FInstancedStruct& Struct : ConstFragmentsToShare)
	{
		const UScriptStruct* ScriptStruct = Struct.GetScriptStruct();
		if (ScriptStruct == nullptr)
		{
			continue;
		}
		FConstSharedStruct Interned = EntityManager.GetOrCreateConstSharedFragment(*ScriptStruct, Struct.GetMemory());
		if (EntityManager.SwapConstSharedFragmentForEntity(EntityHandle, Interned))
		{
			// Bookkeeping goes to a freshly resolved state owning this handle: the broadcasts above (and the swap's own) can have freed or replaced the bound one.
			FEntityMassState* CurrentState = GetState(Entity);
			if (CurrentState != nullptr && CurrentState->EntityHandle == EntityHandle)
			{
				RecordInternedConstSharedFragment(*CurrentState, Entity, Interned);
			}
		}
		else
		{
			UE_LOGF(LogSceneGraphMass, Warning, "Reconciling const shared fragment '%ls' failed to land [%ls]"
				, *GetNameSafe(ScriptStruct), *LexToString(EntityHandle));
		}
	}

	// Sort keeps the pointer-identity hash usable for later grouping (see InternConstFragmentsToShare).
	FEntityMassState* CurrentState = GetState(Entity);
	if (CurrentState != nullptr && CurrentState->EntityHandle == EntityHandle)
	{
		CurrentState->ConstSharedFragmentValues.Sort();
	}
}

// @todo heterogeneous batched creation (group by resulting composition and shared values, one batched create per group) belongs in Mass proper so clients do not hand-roll this layer.
// Builds one group of reserved entities sharing a single (composition, shared values) pair:
// one archetype resolution and one batched create for the whole group, so the creation observers broadcast one entity collection instead of one per entity.
// Then finalizes each member and delivers the queued initialization signals batched per signal name.
// Composition/SharedValues must outlive the batched create; they are consumed before the observers fire.
static void BuildReservedMassEntityGroup(FMassEntityManager& EntityManager
	, const FMassElementBitSet& Composition
	, const FMassArchetypeSharedFragmentValues& SharedValues
	, TConstArrayView<FCreationBuildRequest> Group)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::BuildReservedMassEntityGroup);

	check(!Group.IsEmpty());

	// Snapshot BEFORE the batched create: on the single-entity path Composition aliases the state's live bitset,
	// and reading it after the creation observers ran would compare a self-mutated state against itself, hiding the mutation from the finalize guard below.
	const FMassElementBitSet GroupNonSparseComposition = Composition.AndNot(FMassElementBitSet::GetAllSparseElements());

	const FMassArchetypeHandle ArchetypeHandle = EntityManager.CreateArchetype(Composition, FMassArchetypeCreationParams{"Scene Graph Entity"});

	TArray<FMassEntityHandle, TInlineAllocator<16>> EntityHandles;
	EntityHandles.Reserve(Group.Num());
	for (const FCreationBuildRequest& Request : Group)
	{
		EntityHandles.Add(Request.EntityHandle);
	}

	// The returned creation context is intentionally discarded as an unbound temporary (creation observers fire within the call).
	// Holding an FCreationContext across the calls below is blocked by an engine defect:
	// AutoRTFM transactions adding an extra reference to shared pointers make their behavior inconsistent with non-AutoRTFM builds.
	EntityManager.BatchCreateReservedEntities(ArchetypeHandle, SharedValues, EntityHandles);

	// Initialization signals deliver only after every member is finalized: a listener broadcasts inline and can reenter SceneGraph teardown for any entity of the group.
	TArray<TPair<FName, TArray<FMassEntityHandle>>> SignalBatches;
	UWorld* SignalWorld = nullptr;

	for (const FCreationBuildRequest& Request : Group)
	{
		// A member can be DESTROYED before the batched call returns: the creation notification's processing context
		// flushes the manager's command buffer on destruction, so a Defer().DestroyEntity from a creation observer executes inside the call above.
		// IsEntityBuilt and ReleaseReservedEntity assert on a destroyed handle, and the destroy's own observers can free the state: test validity first and re-resolve.
		if (!EntityManager.IsEntityValid(Request.EntityHandle))
		{
			FEntityMassState* DestroyedStatePtr = GetState(Request.Entity);
			if (DestroyedStatePtr != nullptr && DestroyedStatePtr->EntityHandle == Request.EntityHandle)
			{
				DestroyedStatePtr->EntityHandle.Reset();
				DestroyedStatePtr->CreationState = FEntityMassState::ECreationState::Consumed;
				// As DestroyMassEntity does: a queued entry stops matching the handle reset above, and the offset went with the entity.
				DestroyedStatePtr->bRenderOffsetDirty = false;
				DestroyedStatePtr->bRenderOffsetStaged = false;
			}
			continue;
		}

		// The build can be refused (the rollback path calling the sync API during processing):
		// the refusal covers the whole batched call, so no member was built and no creation observer ran (the State pointers are still valid).
		// Release the reservation and leave the aggregator consumed.
		// Only reachable under an automation test scope - outside tests the sync-API check above is a fatal checkf.
		if (!EntityManager.IsEntityBuilt(Request.EntityHandle))
		{
			EntityManager.ReleaseReservedEntity(Request.EntityHandle);
			Request.State->EntityHandle.Reset();
			Request.State->CreationState = FEntityMassState::ECreationState::Consumed;
			Request.State->bRenderOffsetDirty = false;
			Request.State->bRenderOffsetStaged = false;
			continue;
		}

		// The creation observers above can reenter SceneGraph teardown for any entity of the group,
		// resetting or replacing side-table state (the Request.State pointers may dangle past the batched create).
		// Re-resolve the state and destroy the freshly built entity when this build was disowned (generation bump) or the state no longer owns this handle:
		// the teardown paths assumed an unbuilt handle and could not have destroyed it.
		FEntityMassState* PostCreationStatePtr = GetState(Request.Entity);
		if (PostCreationStatePtr == nullptr
			|| PostCreationStatePtr->BuildGeneration != Request.BuildGeneration
			|| PostCreationStatePtr->EntityHandle != Request.EntityHandle)
		{
			EntityManager.Defer().DestroyEntity(Request.EntityHandle);
			continue;
		}
		FEntityMassState& PostCreationState = *PostCreationStatePtr;

		PostCreationState.CreationState = FEntityMassState::ECreationState::Live;

		// The group's own creation observers can also CONTRIBUTE to a not-yet-finalized member (its state still reads BuildPending during the batched create):
		// elements beyond the group archetype would break the direct value set below, so mutated members reconcile through the live path.
		if (PostCreationState.Composition.AndNot(FMassElementBitSet::GetAllSparseElements()) == GroupNonSparseComposition
			&& PostCreationState.ConstFragmentsToShare.IsEmpty())
		{
			// Second pass to set initial values on the spawned entity
			EntityManager.SetEntityFragmentValues(Request.EntityHandle, PostCreationState.InitialFragmentValues);

			// Set SparseElements (Tags) that are not handled by the archetype
			if (PostCreationState.Composition.HasAny(FMassElementBitSet::GetAllSparseElements()))
			{
				EntityManager.AddSparseElementsToEntity(Request.EntityHandle, PostCreationState.Composition.GetOverlap(FMassElementBitSet::GetAllSparseElements()));
			}
		}
		else
		{
			ReconcileMutatedGroupMember(EntityManager, Request.Entity, PostCreationState, GroupNonSparseComposition, Request.EntityHandle);
		}

		UE_SUPPRESS(LogSceneGraphMass, Verbose,
			{
				UE_VLOG_UELOGF(Request.Entity, LogSceneGraphMass, Verbose, "%hs: Entity[%ls]", __FUNCTION__, *Request.EntityHandle.DebugGetDescription());
			})

		// The reconcile path broadcasts observers that can reenter SceneGraph teardown, freeing or replacing the state:
		// re-resolve before reading the signals instead of trusting the pre-finalize reference.
		FEntityMassState* SignaledStatePtr = GetState(Request.Entity);
		if (SignaledStatePtr == nullptr || SignaledStatePtr->EntityHandle != Request.EntityHandle)
		{
			continue;
		}

		// Snapshot the signals into the delivery batches, keyed by name in first-encounter order.
		for (const FName SignalName : SignaledStatePtr->InitializationSignals)
		{
			TPair<FName, TArray<FMassEntityHandle>>* SignalBatch = SignalBatches.FindByPredicate(
				[SignalName](const TPair<FName, TArray<FMassEntityHandle>>& Candidate)
				{
					return Candidate.Key == SignalName;
				});
			if (SignalBatch == nullptr)
			{
				SignalBatch = &SignalBatches.Emplace_GetRef(SignalName, TArray<FMassEntityHandle>());
			}
			SignalBatch->Value.Add(Request.EntityHandle);
		}
		// Consume the queue: a destroyed-then-re-added entity must not re-emit its first incarnation's signals.
		SignaledStatePtr->InitializationSignals.Reset();
		if (SignalWorld == nullptr)
		{
			SignalWorld = Request.Entity->GetWorld();
		}

		TRACE_OBJECT(Request.Entity);
		TRACE_INSTANCE(Request.Entity, Request.EntityHandle.AsNumber(), FObjectTrace::GetObjectId(Request.Entity), FMassEntityHandle::StaticStruct()
			, FString::Printf(TEXT("Entity[%d:%d]"), Request.EntityHandle.Index, Request.EntityHandle.SerialNumber));
	}

	// A listener reentering teardown here can only affect Live members now, whose destroy path handles them;
	// a handle destroyed by an earlier broadcast is delivered stale, which listeners must tolerate (the single-entity path had the same window between its per-entity broadcasts).
	if (!SignalBatches.IsEmpty() && SignalWorld != nullptr)
	{
		if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(SignalWorld))
		{
			for (const TPair<FName, TArray<FMassEntityHandle>>& SignalBatch : SignalBatches)
			{
				SignalSubsystem->SignalEntities(SignalBatch.Key, SignalBatch.Value);
			}
		}
	}
}

// Builds the reserved Mass entity in State.EntityHandle from the final accumulated state and emits the queued initialization signals.
// Runs synchronously from EnsureMassEntityCreated when the sync API is allowed, or from the deferred Create command at flush time, where synchronous mutation is sanctioned.
static void BuildReservedMassEntity(FMassEntityManager& EntityManager, const TNotNull<verse::entity*> Entity, FEntityMassState& State)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::BuildReservedMassEntity);

	InternConstFragmentsToShare(EntityManager, Entity, State);

	// State's composition and shared values are safe to pass by reference: the group build only reads them
	// before its creation observers can invalidate State.
	const FCreationBuildRequest Request{Entity, &State, State.EntityHandle, State.BuildGeneration};
	BuildReservedMassEntityGroup(EntityManager, State.Composition, State.ConstSharedFragmentValues, MakeArrayView(&Request, 1));
}

// Re-resolves the aggregator state a queued creation belongs to.
// Returns null when the owning entity died, the build was disowned (generation bump), or the state no longer owns the handle,
// releasing the still-reserved handle, which the queue entry owns until the build runs.
static FEntityMassState* ResolvePendingCreationState(FMassEntityManager& EntityManager
	, verse::entity* Entity
	, const FMassEntityHandle EntityHandle
	, const uint32 BuildGeneration)
{
	FEntityMassState* StatePtr = Entity != nullptr ? GetState(Entity) : nullptr;
	if (StatePtr != nullptr
		&& StatePtr->IsBuildPending()
		&& StatePtr->BuildGeneration == BuildGeneration
		&& StatePtr->EntityHandle == EntityHandle)
	{
		return StatePtr;
	}

	if (EntityManager.IsEntityValid(EntityHandle) && !EntityManager.IsEntityBuilt(EntityHandle))
	{
		EntityManager.ReleaseReservedEntity(EntityHandle);
	}
	return nullptr;
}

// Grouped build of a creation batch, run where synchronous Mass mutation is sanctioned:
// from the outermost scope close outside processing, or from the single deferred create command that close pushed instead.
static void BuildPendingEntityCreations(FMassEntityManager& EntityManager, TConstArrayView<FPendingEntityCreation> Entries)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::BuildPendingEntityCreations);

	TArray<FCreationBuildRequest> Requests;
	Requests.Reserve(Entries.Num());
	for (const FPendingEntityCreation& Entry : Entries)
	{
		Requests.Add({Entry.Entity.Get(), /*State*/ nullptr, Entry.EntityHandle, Entry.BuildGeneration});
	}

	// Group by (non-sparse composition, shared values) - the pair BatchCreateReservedEntities takes once for a whole call.
	// Sparse elements are stripped from the key because archetype identity ignores them (see FMassEntityManager::CreateArchetype); the sparse pass stays per member at finalize.
	// Each group snapshots its key: an earlier group's creation observers can mutate a later member's pending state, which the pre-build recheck below detects against the snapshot.
	// The hash requires sorted, interned values (see the InternConstFragmentsToShare call below); it prefilters and HasSameValues/operator== decide.
	struct FCreationGroup
	{
		FMassElementBitSet Composition;
		FMassArchetypeSharedFragmentValues SharedValues;
		TArray<int32> RequestIndices;
	};
	TArray<FCreationGroup> Groups;
	TMap<uint32, TArray<int32, TInlineAllocator<1>>> GroupsByKeyHash;
	TArray<FCreationBuildRequest> GroupMembers;
	TArray<int32> DriftedIndices;

	// Grouped rounds: build the pending set grouped, then re-group whatever drifted and go again -
	// a drifted rebuild's own creation observers can drift further pending members, so one drifted pass is not enough.
	// Termination: grouping fires no observers, so a round's first checked member sees exactly the state it was grouped against and cannot drift;
	// every round therefore builds or drops at least one member.
	TArray<int32> PendingIndices;
	PendingIndices.Reserve(Requests.Num());
	for (int32 RequestIndex = 0; RequestIndex < Requests.Num(); ++RequestIndex)
	{
		PendingIndices.Add(RequestIndex);
	}
	while (!PendingIndices.IsEmpty())
	{
		Groups.Reset();
		GroupsByKeyHash.Reset();
		for (const int32 RequestIndex : PendingIndices)
		{
			const FCreationBuildRequest& Request = Requests[RequestIndex];
			// Prior rounds' builds ran observers that may have freed or replaced the cached aggregator state,
			// and drifted members can carry fresh un-interned const-shared contributions: resolve and intern anew every round.
			// The pointer goes stale at the first build below; the build loop re-resolves per member.
			FEntityMassState* StatePtr = ResolvePendingCreationState(EntityManager, Request.Entity, Request.EntityHandle, Request.BuildGeneration);
			if (StatePtr == nullptr)
			{
				continue;
			}
			InternConstFragmentsToShare(EntityManager, Request.Entity, *StatePtr);

			FMassElementBitSet NonSparseComposition = StatePtr->Composition.AndNot(FMassElementBitSet::GetAllSparseElements());
			const uint32 KeyHash = HashCombine(GetTypeHash(NonSparseComposition), GetTypeHash(StatePtr->ConstSharedFragmentValues));

			TArray<int32, TInlineAllocator<1>>& CandidateGroups = GroupsByKeyHash.FindOrAdd(KeyHash);
			int32 GroupIndex = INDEX_NONE;
			for (const int32 CandidateIndex : CandidateGroups)
			{
				if (Groups[CandidateIndex].Composition == NonSparseComposition
					&& Groups[CandidateIndex].SharedValues.HasSameValues(StatePtr->ConstSharedFragmentValues))
				{
					GroupIndex = CandidateIndex;
					break;
				}
			}
			if (GroupIndex == INDEX_NONE)
			{
				GroupIndex = Groups.Emplace(FCreationGroup{MoveTemp(NonSparseComposition), StatePtr->ConstSharedFragmentValues, {}});
				CandidateGroups.Add(GroupIndex);
			}
			Groups[GroupIndex].RequestIndices.Add(RequestIndex);
		}

		DriftedIndices.Reset();
		for (const FCreationGroup& CreationGroup : Groups)
		{
			GroupMembers.Reset();
			for (const int32 RequestIndex : CreationGroup.RequestIndices)
			{
				const FCreationBuildRequest& Request = Requests[RequestIndex];
				FEntityMassState* StatePtr = ResolvePendingCreationState(EntityManager, Request.Entity, Request.EntityHandle, Request.BuildGeneration);
				if (StatePtr == nullptr)
				{
					continue;
				}
				// Pending state drifted from the group snapshot (a contribution made by an earlier group's observers):
				// the member no longer belongs in this archetype and re-groups into the next round, from its current state.
				if (!StatePtr->ConstFragmentsToShare.IsEmpty()
					|| !(StatePtr->Composition.AndNot(FMassElementBitSet::GetAllSparseElements()) == CreationGroup.Composition)
					|| !StatePtr->ConstSharedFragmentValues.HasSameValues(CreationGroup.SharedValues))
				{
					DriftedIndices.Add(RequestIndex);
					continue;
				}
				GroupMembers.Add({Request.Entity, StatePtr, Request.EntityHandle, Request.BuildGeneration});
			}
			if (!GroupMembers.IsEmpty())
			{
				BuildReservedMassEntityGroup(EntityManager, CreationGroup.Composition, CreationGroup.SharedValues, GroupMembers);
			}
		}
		// Swap keeps both arrays at their peak capacity across rounds.
		Swap(PendingIndices, DriftedIndices);
	}
}

// Flushes the collected batch at the outermost scope close: builds each world's entries grouped,
// either synchronously or - while Mass is processing - through one deferred create command per world (replacing what would have been one command per entity).
static void FlushPendingEntityCreations()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::FlushPendingEntityCreations);

	// Reentrant creations queued by the builds below (a creation observer adding entities to the scene) collect into a fresh array and flush from their own scope.
	TArray<FPendingEntityCreation> Entries = MoveTemp(GPendingEntityCreations);

	// Entries almost always share one world; the loop peels one world's entries per pass to stay correct when not.
	while (!Entries.IsEmpty())
	{
		const TWeakObjectPtr<UWorld> BatchWorld = Entries[0].World;
		TArray<FPendingEntityCreation> WorldEntries;
		WorldEntries.Reserve(Entries.Num());
		for (const FPendingEntityCreation& Entry : Entries)
		{
			if (Entry.World == BatchWorld)
			{
				WorldEntries.Add(Entry);
			}
		}
		Entries.RemoveAll([&BatchWorld](const FPendingEntityCreation& Entry)
			{
				return Entry.World == BatchWorld;
			});

		UWorld* World = BatchWorld.Get();
		UMassEntitySubsystem* EntitySubsystem = World != nullptr ? UWorld::GetSubsystem<UMassEntitySubsystem>(World) : nullptr;
		if (EntitySubsystem == nullptr)
		{
			// No entity manager to build into or release against (the world tore down): the reservations died with it.
			continue;
		}

		FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
		if (UE::SceneGraph::Private::bDeferWhileProcessing && EntityManager.RequiresDeferredCommands())
		{
			EntityManager.Defer().PushCommand<FMassDeferredCreateCommand>(
				[PendingEntries = MoveTemp(WorldEntries)](FMassEntityManager& Manager)
				{
					BuildPendingEntityCreations(Manager, PendingEntries);
				});
			continue;
		}

		BuildPendingEntityCreations(EntityManager, WorldEntries);
	}
}

FScopedEntityCreationBatch::FScopedEntityCreationBatch()
{
	// An off-game-thread scope is inert instead of racing the batch globals.
	bOpened = ensureMsgf(IsInGameThread(), TEXT("%hs: creation batch scopes require the game thread"), __FUNCTION__);
	if (bOpened)
	{
		++GEntityCreationBatchScopeDepth;
	}
}

FScopedEntityCreationBatch::~FScopedEntityCreationBatch()
{
	if (!bOpened)
	{
		return;
	}
	--GEntityCreationBatchScopeDepth;
	if (GEntityCreationBatchScopeDepth == 0 && !GPendingEntityCreations.IsEmpty())
	{
		FlushPendingEntityCreations();
	}
}

static void EnsureMassEntityCreatedInternal(TNotNull<verse::entity*> Entity, const bool bAllowBatching)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::EnsureMassEntityCreated);

	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr)
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	// Already built, or a deferred build is already queued.
	if (State.CreationState == FEntityMassState::ECreationState::Live || State.CreationState == FEntityMassState::ECreationState::BuildPending)
	{
		return;
	}

	// A build from a previously consumed aggregator is a new incarnation: its predecessor's undelivered signals die with it.
	// Gated on the incoming state: a first build carries signals queued during initialize (AddInitializationSignal), which delivery still owes.
	if (State.CreationState == FEntityMassState::ECreationState::Consumed)
	{
		State.InitializationSignals.Reset();
	}

	// Mark the aggregator as consumed regardless of whether a Mass entity ends up being created,
	// so that subsequent contributions take the ignore path instead of re-accumulating.
	State.CreationState = FEntityMassState::ECreationState::Consumed;

	if (!UE::SceneGraph::Private::ShouldCreateMassEntity())
	{
		return;
	}

	// Not adding root entity to Mass as they are not required and might allocate pages in Mass even if there are no children.
	// UE::SceneGraphMass::DoesWorldHostMassEntities and DoesWorldHostMassSimulation answer no for a root entity because of this skip.
	if (Entity->IsRootEntity())
	{
		return;
	}

	UWorld* World = Entity->GetWorld();
	UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
	if (EntitySubsystem == nullptr)
	{
		return;
	}

	// The entity is built at its render pose: no end-of-frame publication has evaluated it yet.
	StageInitialRenderOffset(Entity, State);
	// After the render offset: the handler may reevaluate the transform to answer, and the offset is measured from the pose that leaves.
	RefreshPendingTransform(Entity, State);

	// Seed the back-pointer fragment so each Mass entity carries a reference to its owning verse::entity.
	const FVerseEntityFragment VerseEntityFragment(Entity);
	AddInitializationFragmentToState(State, Entity, FConstStructView::Make(VerseEntityFragment));

	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

	// Reserve the handle immediately in all paths: reservation is allowed during processing,
	// and the handle is stable across the (possibly deferred or batched) build, so dependent state can key off it right away.
	State.EntityHandle = EntityManager.ReserveEntity();
	if (!State.EntityHandle.IsSet())
	{
		return;
	}

	// Queue with the active creation batch: the build runs grouped when the outermost scope closes.
	// Same aggregator contract as the deferred build below - BuildPending, contributions keep accumulating,
	// and the queue entry owns the reserved handle until the flush builds or releases it.
	// An off-game-thread caller skips the queue instead of corrupting the batch globals.
	if (bAllowBatching && GEntityCreationBatchScopeDepth > 0 && UE::SceneGraph::Private::bBatchEntityCreation
		&& ensureMsgf(IsInGameThread(), TEXT("%hs: batching the Mass entity build requires the game thread"), __FUNCTION__))
	{
		State.CreationState = FEntityMassState::ECreationState::BuildPending;
		GPendingEntityCreations.Add({Entity, World, State.EntityHandle, State.BuildGeneration});
		return;
	}

	if (UE::SceneGraph::Private::bDeferWhileProcessing && EntityManager.RequiresDeferredCommands())
	{
		State.CreationState = FEntityMassState::ECreationState::BuildPending;

		ensureMsgf(IsInGameThread(), TEXT("%hs: deferring the Mass entity build requires the game thread"), __FUNCTION__);

		// The deferred command owns the reserved handle until the build runs:
		// when the build was canceled before the flush (entity destroyed or state reset), the command releases the reservation itself.
		// The cancellation paths never queue a destroy for an unbuilt handle, so there is no double release.
		EntityManager.Defer().PushCommand<FMassDeferredCreateCommand>(
			[WeakEntity = TWeakObjectPtr<verse::entity>(Entity), EntityHandle = State.EntityHandle, BuildGeneration = State.BuildGeneration](FMassEntityManager& Manager)
			{
				// A dead owner briefly leaves the side-table entry BuildPending with the released handle:
				// nothing can reach it anymore (the entity is unreachable pending BeginDestroy, which calls
				// ResetMassState and deletes the entry), so releasing without touching the state is safe.
				verse::entity* PendingEntity = WeakEntity.Get();
				if (FEntityMassState* PendingState = ResolvePendingCreationState(Manager, PendingEntity, EntityHandle, BuildGeneration))
				{
					BuildReservedMassEntity(Manager, PendingEntity, *PendingState);
				}
			});
		return;
	}

	BuildReservedMassEntity(EntityManager, Entity, State);
}

void EnsureMassEntityCreated(TNotNull<verse::entity*> Entity)
{
	EnsureMassEntityCreatedInternal(Entity, /*bAllowBatching*/ true);
}

void MarkMassEntityPendingDestroy(TNotNull<verse::entity*> Entity)
{
	if (FEntityMassState* StatePtr = GetState(Entity))
	{
		// A stuck flag means a previous mark was never followed by its DestroyMassEntity (the only clearing site),
		// which silently no-ops every element removal on the entity for the rest of its life - see the header contract.
		ensureMsgf(!StatePtr->bPendingDestroy, TEXT("%hs: '%s' is already marked pending destroy - was a previous mark not followed by DestroyMassEntity?")
			, __FUNCTION__, *GetPathNameSafe(Entity));
		StatePtr->bPendingDestroy = true;
	}
}

#if WITH_EDITOR
/**
 * Takes the entity's typed element back from the Mass entity about to be queued for destruction.
 * The entity destroys that element when it is collected, which can come before the queue is flushed.
 * A prefab recompile collects the entities it replaced right away, and a preview world that is not drawn again flushes nothing.
 * A handle still in the fragment by then references a destroyed element.
 */
static void ReleaseTypedElement(FMassEntityManager& EntityManager, const FMassEntityHandle EntityHandle)
{
	// Mass is processing, or this is not the game thread: the fragment is not safe to write.
	// While Mass is processing, the destruction queued next runs when that processing ends.
	if (EntityManager.RequiresDeferredCommands() || !EntityManager.IsEntityActive(EntityHandle))
	{
		return;
	}

	if (FMassTypeElementFragment* TypeElementFragment = EntityManager.GetFragmentDataPtr<FMassTypeElementFragment>(EntityHandle))
	{
		TypeElementFragment->TypeElementHandle.Release();
	}
}
#endif // WITH_EDITOR

void DestroyMassEntity(TNotNull<verse::entity*> Entity)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::DestroyMassEntity);

	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr)
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	if (State.EntityHandle.IsSet() && !State.IsLive())
	{
		// A build for this handle is still in flight: either the deferred Create command has not run yet
		// (BuildPending), or a build is mid-creation-observers higher up this call stack and reentered here.
		// Cancel by disowning the handle: the build detects the generation bump when it resumes and releases
		// (unbuilt) or destroys (built) the handle itself - queueing a destroy here too would double-destroy it.
		UE_SUPPRESS(LogSceneGraphMass, Verbose,
		{
			UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "%hs: Entity[%ls] canceled in-flight build", __FUNCTION__, *State.EntityHandle.DebugGetDescription());
		})

		++State.BuildGeneration;
		State.EntityHandle.Reset();
		State.CreationState = FEntityMassState::ECreationState::Consumed;

		// Same reason as the live branch below: the queue entry stops matching the handle reset above, so the flush skips it without clearing this flag,
		// and a stuck flag would block every future re-queue for this entity.
		State.bTransformDirty = false;
		State.bRenderOffsetDirty = false;
		State.bRenderOffsetStaged = false;
	}
	else if (State.EntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			UE_SUPPRESS(LogSceneGraphMass, Verbose,
			{
				UE_VLOG_UELOGF(Entity, LogSceneGraphMass, Verbose, "%hs: Entity[%ls]", __FUNCTION__, *State.EntityHandle.DebugGetDescription());
			})

			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
#if WITH_EDITOR
			ReleaseTypedElement(EntityManager, State.EntityHandle);
#endif // WITH_EDITOR
			EntityManager.Defer().DestroyEntity(State.EntityHandle);
		}

		TRACE_INSTANCE_LIFETIME_END(Entity, State.EntityHandle.AsNumber());
		State.EntityHandle.Reset();
		State.CreationState = FEntityMassState::ECreationState::Consumed;

		// Drop any pending transform publication: its queue entry no longer matches the (now reset) handle and the flush will skip it without touching this flag.
		State.bTransformDirty = false;
		State.bRenderOffsetDirty = false;
		State.bRenderOffsetStaged = false;
	}

	// Clear the teardown flag so element-removal calls behave normally again if the owning entity is later re-added to the scene and a fresh Mass entity is created.
	State.bPendingDestroy = false;
}

void ResetMassState(TNotNull<verse::entity*> Entity)
{
	GEntityMassStates.Remove(Entity);
}

//~ Detached Mass entities -----------------------------------------------------------------------

bool CanCreateDetachedMassEntities(TNotNull<UWorld*> World)
{
	check(IsInGameThread());

	if (!UE::SceneGraph::Private::ShouldCreateMassEntity())
	{
		return false;
	}

	const UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
	return EntitySubsystem != nullptr && !EntitySubsystem->GetEntityManager().RequiresDeferredCommands();
}

bool CreateDetachedMassEntities(TNotNull<UWorld*> World, TConstArrayView<FDetachedMassEntityDesc> Descs, TArray<FMassEntityHandle>& OutEntityHandles)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::CreateDetachedMassEntities);
	check(IsInGameThread());

	OutEntityHandles.Reset();
	OutEntityHandles.SetNum(Descs.Num());

	if (!CanCreateDetachedMassEntities(World))
	{
		return false;
	}

	FMassEntityManager& EntityManager = UWorld::GetSubsystem<UMassEntitySubsystem>(World)->GetMutableEntityManager();

	const FMassElementBitSet& AllSparseElements = FMassElementBitSet::GetAllSparseElements();

	// Same grouping as BuildPendingEntityCreations: by (non-sparse composition, shared values), the pair one batched create takes.
	// Nothing can drift here, as the descs are values no creation observer can reach.
	struct FCreationGroup
	{
		FMassElementBitSet Composition;
		FMassArchetypeSharedFragmentValues SharedValues;
		TArray<int32> DescIndices;
	};
	TArray<FCreationGroup> Groups;
	TMap<uint32, TArray<int32, TInlineAllocator<1>>> GroupsByKeyHash;
	TArray<FMassElementBitSet> SparseCompositions;
	SparseCompositions.SetNum(Descs.Num());

	// Resolving a desc interns its const shared fragments, which hashes their values. Descs that point to the same shared object, with
	// fragments of the same types, resolve to the same group: they are found again by that pointer, so the entities that have their
	// shared values in common, which is most of them, are resolved once between them
	struct FResolvedDesc
	{
		TArray<const UScriptStruct*, TInlineAllocator<4>> FragmentTypes;
		FMassElementBitSet SparseComposition;
		int32 GroupIndex = INDEX_NONE;
	};
	TMap<const FDetachedMassEntitySharedDesc*, TArray<FResolvedDesc, TInlineAllocator<1>>> ResolvedByShared;
	static const FDetachedMassEntitySharedDesc NothingShared;

	for (int32 DescIndex = 0; DescIndex < Descs.Num(); ++DescIndex)
	{
		const FDetachedMassEntityDesc& Desc = Descs[DescIndex];
		const FDetachedMassEntitySharedDesc& Shared = Desc.Shared ? *Desc.Shared : NothingShared;

		TArray<FResolvedDesc, TInlineAllocator<1>>& ResolvedDescs = ResolvedByShared.FindOrAdd(&Shared);
		const FResolvedDesc* Resolved = nullptr;
		for (const FResolvedDesc& Candidate : ResolvedDescs)
		{
			bool bSameFragmentTypes = Candidate.FragmentTypes.Num() == Desc.Fragments.Num();
			for (int32 FragmentIndex = 0; bSameFragmentTypes && FragmentIndex < Desc.Fragments.Num(); ++FragmentIndex)
			{
				bSameFragmentTypes = Candidate.FragmentTypes[FragmentIndex] == Desc.Fragments[FragmentIndex].GetScriptStruct();
			}
			if (bSameFragmentTypes)
			{
				Resolved = &Candidate;
				break;
			}
		}

		if (Resolved == nullptr)
		{
			FResolvedDesc NewResolved;

			FMassElementBitSet Composition;
			for (const FInstancedStruct& Fragment : Desc.Fragments)
			{
				checkf(UE::Mass::IsA<FMassFragment>(Fragment.GetScriptStruct()), TEXT("Given struct doesn't represent a valid fragment type. Make sure to inherit from FMassFragment or one of its child-types."));
				Composition.Add(Fragment.GetScriptStruct());
				NewResolved.FragmentTypes.Add(Fragment.GetScriptStruct());
			}
			for (const UScriptStruct* Tag : Shared.Tags)
			{
				Composition.Add(Tag);
			}

			// Interned and sorted, so equal values compare and hash as the same instance (see InternConstFragmentsToShare)
			FMassArchetypeSharedFragmentValues SharedValues;
			for (const FInstancedStruct& ConstSharedFragment : Shared.ConstSharedFragments)
			{
				const UScriptStruct* FragmentType = ConstSharedFragment.GetScriptStruct();
				checkf(UE::Mass::IsA<FMassConstSharedFragment>(FragmentType), TEXT("Given struct doesn't represent a valid const shared fragment type. Make sure to inherit from FMassConstSharedFragment or one of its child-types."));
				if (ensureMsgf(!Composition.Contains(FragmentType), TEXT("Const shared fragment '%s' given twice for one detached Mass entity"), *GetNameSafe(FragmentType)))
				{
					Composition.Add(FragmentType);
					SharedValues.Add(EntityManager.GetOrCreateConstSharedFragment(*FragmentType, ConstSharedFragment.GetMemory()));
				}
			}
			SharedValues.Sort();

			NewResolved.SparseComposition = Composition.GetOverlap(AllSparseElements);
			FMassElementBitSet NonSparseComposition = Composition.AndNot(AllSparseElements);
			const uint32 KeyHash = HashCombine(GetTypeHash(NonSparseComposition), GetTypeHash(SharedValues));

			// Equal values in distinct shared objects still land in one group
			TArray<int32, TInlineAllocator<1>>& CandidateGroups = GroupsByKeyHash.FindOrAdd(KeyHash);
			for (const int32 CandidateIndex : CandidateGroups)
			{
				if (Groups[CandidateIndex].Composition == NonSparseComposition && Groups[CandidateIndex].SharedValues.HasSameValues(SharedValues))
				{
					NewResolved.GroupIndex = CandidateIndex;
					break;
				}
			}
			if (NewResolved.GroupIndex == INDEX_NONE)
			{
				NewResolved.GroupIndex = Groups.Emplace(FCreationGroup{MoveTemp(NonSparseComposition), MoveTemp(SharedValues), {}});
				CandidateGroups.Add(NewResolved.GroupIndex);
			}

			Resolved = &ResolvedDescs.Add_GetRef(MoveTemp(NewResolved));
		}

		SparseCompositions[DescIndex] = Resolved->SparseComposition;
		Groups[Resolved->GroupIndex].DescIndices.Add(DescIndex);
	}

	// Signaled only after every entity is built (see BuildReservedMassEntityGroup)
	TArray<FMassEntityHandle> CreatedHandles;
	CreatedHandles.Reserve(Descs.Num());
	TArray<FMassEntityHandle> GroupHandles;

	for (const FCreationGroup& CreationGroup : Groups)
	{
		// The archetype SceneGraph entities of the same composition live in: only the missing FVerseEntityFragment tells them apart
		const FMassArchetypeHandle ArchetypeHandle = EntityManager.CreateArchetype(CreationGroup.Composition, FMassArchetypeCreationParams{"Scene Graph Entity"});

		GroupHandles.Reset(CreationGroup.DescIndices.Num());
		for (int32 MemberIndex = 0; MemberIndex < CreationGroup.DescIndices.Num(); ++MemberIndex)
		{
			GroupHandles.Add(EntityManager.ReserveEntity());
		}

		// The returned creation context is discarded on purpose: the creation observers fire within the call (see BuildReservedMassEntityGroup)
		EntityManager.BatchCreateReservedEntities(ArchetypeHandle, CreationGroup.SharedValues, GroupHandles);

		for (int32 MemberIndex = 0; MemberIndex < CreationGroup.DescIndices.Num(); ++MemberIndex)
		{
			const FMassEntityHandle EntityHandle = GroupHandles[MemberIndex];

			// A creation observer can destroy a member before the batched call returns, and the build can be refused as a whole
			if (!EntityManager.IsEntityValid(EntityHandle))
			{
				continue;
			}
			if (!EntityManager.IsEntityBuilt(EntityHandle))
			{
				EntityManager.ReleaseReservedEntity(EntityHandle);
				continue;
			}

			const int32 DescIndex = CreationGroup.DescIndices[MemberIndex];
			const FDetachedMassEntityDesc& Desc = Descs[DescIndex];

			EntityManager.SetEntityFragmentValues(EntityHandle, Desc.Fragments);
			if (!SparseCompositions[DescIndex].IsEmpty())
			{
				EntityManager.AddSparseElementsToEntity(EntityHandle, SparseCompositions[DescIndex]);
			}

			OutEntityHandles[DescIndex] = EntityHandle;
			CreatedHandles.Add(EntityHandle);
		}
	}

	if (!CreatedHandles.IsEmpty())
	{
		if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(World))
		{
			SignalSubsystem->SignalEntities(UE::Mass::Signals::TransformChanged, CreatedHandles);
		}
	}

	return true;
}

void DestroyDetachedMassEntities(TNotNull<UWorld*> World, TConstArrayView<FMassEntityHandle> EntityHandles)
{
	check(IsInGameThread());

	const UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
	if (EntitySubsystem == nullptr)
	{
		// The entities died with the entity manager
		return;
	}

	const FMassEntityManager& EntityManager = EntitySubsystem->GetEntityManager();
	TArray<FMassEntityHandle> EntitiesToDestroy;
	EntitiesToDestroy.Reserve(EntityHandles.Num());
	for (const FMassEntityHandle EntityHandle : EntityHandles)
	{
		if (EntityHandle.IsSet() && EntityManager.IsEntityValid(EntityHandle))
		{
			EntitiesToDestroy.Add(EntityHandle);
		}
	}

	// Deferred like DestroyMassEntity: the destroy is legal whether or not Mass is processing
	if (!EntitiesToDestroy.IsEmpty())
	{
		EntityManager.Defer().DestroyEntities(MoveTemp(EntitiesToDestroy));
	}
}

bool SetDetachedMassEntityTransforms(TNotNull<UWorld*> World, TConstArrayView<TPair<FMassEntityHandle, FTransform>> Transforms)
{
	check(IsInGameThread());

	UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
	if (EntitySubsystem == nullptr)
	{
		return false;
	}

	// Direct fragment writes would race the processors (see FlushWorldQueue)
	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
	if (EntityManager.IsProcessing())
	{
		return false;
	}

	TArray<FMassEntityHandle> EntitiesToSignal;
	EntitiesToSignal.Reserve(Transforms.Num());
	for (const TPair<FMassEntityHandle, FTransform>& Transform : Transforms)
	{
		if (!EntityManager.IsEntityValid(Transform.Key) || !EntityManager.IsEntityBuilt(Transform.Key))
		{
			continue;
		}

		if (FTransformFragment* Fragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(Transform.Key))
		{
			Fragment->SetTransform(Transform.Value);
			EntitiesToSignal.Add(Transform.Key);
		}
	}

	if (!EntitiesToSignal.IsEmpty())
	{
		if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(World))
		{
			SignalSubsystem->SignalEntities(UE::Mass::Signals::TransformChanged, EntitiesToSignal);
		}
	}

	return true;
}

} // namespace UE::SceneGraphAPI::Mass

int32 UE::SceneGraphAPI::Mass::GNumQueuesWithRenderOffsetWork = 0;

void FSceneGraphMassTransformQueue::SyncRenderOffsetWorkCount()
{
	const bool bHasWork = HasRenderOffsetWork();
	if (bHasWork != bCountedRenderOffsetWork)
	{
		bCountedRenderOffsetWork = bHasWork;
		UE::SceneGraphAPI::Mass::GNumQueuesWithRenderOffsetWork += bHasWork ? 1 : -1;
	}
}

FSceneGraphMassTransformQueue::~FSceneGraphMassTransformQueue()
{
	// Release is idempotent, so the owner's earlier explicit call (timed before the phases are destroyed) stays the primary path.
	Release();
}

void FSceneGraphMassTransformQueue::Release()
{
	// Clears the per-entity dirty flags the entries hold; abandoning them would silence those entities' publication forever.
	UE::SceneGraphAPI::Mass::ReleaseDirtyTransformEntries(*this);
	UE::SceneGraphAPI::Mass::ReleaseRenderOffsetEntries(*this);

	// Tolerates an execution manager that is already gone at shutdown.
	if (FExecutionManager* ExecutionManager = FExecutionManager::TryGet())
	{
		ExecutionManager->Unregister(PublicationNode);
	}
}
