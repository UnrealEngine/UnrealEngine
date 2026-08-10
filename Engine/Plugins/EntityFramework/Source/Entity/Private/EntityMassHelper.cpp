// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMassHelper.h"

#include "Engine/World.h"
#include "Entity.h"
#include "EntityCommonFragments.h"
#include "EntityMassTransformQueue.h"
#include "SceneGraphMassSubsystem.h"
#include "Mass/CommandBuffer.h"
#include "MassCommonFragments.h"
#include "MassEngineTypes.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityView.h"
#include "MassSignalSubsystem.h"
#include "ObjectTrace.h"
#include "VisualLogger/VisualLogger.h"

#include "Misc/ScopeExit.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/UObjectArray.h"

#ifndef UE_SCENE_GRAPH_CREATE_MASS_ENTITY
#define UE_SCENE_GRAPH_CREATE_MASS_ENTITY 1
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphMass, Warning, All);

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
	TEXT("Batches SceneGraph transform publication into Mass: transform changes are queued and flushed once per frame"
		" (FTransformFragment writes plus one TransformChanged signal per world) instead of being pushed per entity."
		"\nSet to false to roll back to the legacy immediate per-entity publication, which writes the fragment inline"
		" and is known to race a running processor; for A-B measurement only."
		"\nCategory: [SceneGraph]"),
	ECVF_Default);
} // UE::SceneGraph::Private

/**
 * Per-entity Mass aggregator state, owned by verse::entity and accessed through the helper API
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
		 * A handle is reserved and a deferred build command is queued (creation was requested while Mass was processing):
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

namespace UE::SceneGraphAPI::Mass
{

//~ Internal helpers ----------------------------------------------------------------------------

static FEntityMassState* GetState(TNotNull<const verse::entity*> Entity)
{
	return GEntityMassStates.Find(Entity);
}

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

static void FlushWorldQueue(TNotNull<UWorld*> World, FSceneGraphMassTransformQueue& Queue);

static void AddInitializationFragmentToState(FEntityMassState& State, const verse::entity* Entity, FConstStructView Fragment)
{
	const UScriptStruct* FragmentType = Fragment.GetScriptStruct();
	checkf(UE::Mass::IsA<FMassFragment>(FragmentType), TEXT("Given struct doesn't represent a valid fragment type. Make sure to inherit from FMassFragment or one of its child-types."));

	UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Added initialization fragment '%s' to '%s'"), *GetNameSafe(FragmentType), *GetPathNameSafe(Entity));

	if (!State.Composition.Contains(FragmentType))
	{
		State.Composition.Add(FragmentType);
		State.InitialFragmentValues.Emplace(Fragment);
	}
	else if (!State.InitialFragmentValues.ContainsByPredicate(FStructTypeEqualOperator(FragmentType)))
	{
		State.InitialFragmentValues.Emplace(Fragment);
	}
}

static void RemoveInitializationFragmentFromState(FEntityMassState& State, const verse::entity* Entity, TNotNull<const UScriptStruct*> FragmentType)
{
	checkf(UE::Mass::IsA<FMassFragment>(FragmentType), TEXT("Given struct doesn't represent a valid fragment type. Make sure to inherit from FMassFragment or one of its child-types."));

	UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Removed initialization fragment '%s' from '%s'"), *GetNameSafe(FragmentType), *GetPathNameSafe(Entity));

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
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Added initialization const shared fragment '%s' to '%s'"), *GetNameSafe(FragmentType), *GetPathNameSafe(Entity));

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
	// mirroring how SyncComponentNotificationState advanced a freshly-created transient component to
	// the owning entity's current notification state.
	if (State.CreationState == FEntityMassState::ECreationState::Accumulating && Entity->IsInScene())
	{
		EnsureMassEntityCreated(Entity);

		// The build's creation observers can reenter SceneGraph teardown and delete or replace the entry:
		// re-resolve instead of returning the possibly dangling reference bound above.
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

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Added tag '%s' to '%s' [%s]")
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
			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Added initialization tag '%s' to '%s'")
				, *GetNameSafe(DesiredTagType)
				, *GetPathNameSafe(Entity));

			State.Composition.Add(DesiredTagType);
		}
	}
	else
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)")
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

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Removed tag '%s' from '%s' [%s]")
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
			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Removed initialization tag '%s' from '%s'")
				, *GetNameSafe(TagTypeToRemove)
				, *GetPathNameSafe(Entity));

			State.Composition.Remove(TagTypeToRemove);
		}
	}
	else
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)")
			, __FUNCTION__);
	}
}

void AddFragmentInstance(TNotNull<verse::entity*> Entity, FConstStructView Fragment)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::AddFragmentInstance);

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
				, [FragmentInstance = FInstancedStruct{Fragment}](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
				{
					Manager.AddFragmentInstanceListToEntity(EntityHandle, { FragmentInstance });
				});

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Added fragment instance '%s' to '%s' [%s]")
				, *GetNameSafe(Fragment.GetScriptStruct())
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));
		}
	}
	// Entity not created yet so we add the fragment to the composition
	else if (State.IsAccumulating())
	{
		AddInitializationFragmentToState(State, Entity, Fragment);
	}
	else
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)")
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

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Removed %d elements from '%s' [%s]")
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
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)")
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

bool SwapConstFragmentToShare(TNotNull<verse::entity*> Entity, FInstancedStruct&& DesiredSharedFragment)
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
				// Deferred while Mass is processing: the swap runs at the next command flush; the value is interned at execution time.
				// No same-value skip at call time - the live value is stale against commands already queued in this window.
				const UScriptStruct* FragmentType = DesiredSharedFragment.GetScriptStruct();
				PushLiveMutationCommand(EntityManager, State.EntityHandle
					, [Fragment = MoveTemp(DesiredSharedFragment)](FMassEntityManager& Manager, const FMassEntityHandle EntityHandle)
					{
						// Two changes queued in one window can produce identical values, making this swap a no-op by execution time - absorb it.
						if (MatchesLiveConstSharedFragment(Manager, EntityHandle, Fragment))
						{
							return;
						}
						// No result check: the swap cannot fail once the value is interned on the line below.
						Manager.SwapConstSharedFragmentForEntity(EntityHandle
							, Manager.GetOrCreateConstSharedFragment(*Fragment.GetScriptStruct(), Fragment.GetMemory()));
					});

				UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Queued swap of const shared fragment '%s' for '%s' [%s]")
					, *GetNameSafe(FragmentType)
					, *GetPathNameSafe(Entity)
					, *LexToString(State.EntityHandle));

				return true;
			}

			if (MatchesLiveConstSharedFragment(EntityManager, State.EntityHandle, DesiredSharedFragment))
			{
				UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Absorbed same-value swap of const shared fragment '%s' for '%s' [%s]")
					, *GetNameSafe(DesiredSharedFragment.GetScriptStruct())
					, *GetPathNameSafe(Entity)
					, *LexToString(State.EntityHandle));
				return true;
			}

			const bool bResult = EntityManager.SwapConstSharedFragmentForEntity(State.EntityHandle
				, EntityManager.GetOrCreateConstSharedFragment(*DesiredSharedFragment.GetScriptStruct(), DesiredSharedFragment.GetMemory()));

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%s const shared fragment '%s' for '%s' [%s]")
				, bResult ? TEXT("Swapped") : TEXT("Failed to swap")
				, *GetNameSafe(DesiredSharedFragment.GetScriptStruct())
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));

			return bResult;
		}
	}
	// Entity not created yet so we queue the fragment to add it when the entity is added to the scene
	else if (State.IsAccumulating())
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Replaced initial const shared fragment '%s' for '%s'")
			, *GetNameSafe(DesiredSharedFragment.GetScriptStruct())
			, *GetPathNameSafe(Entity));

		FInstancedStruct* ExistingFragment = State.ConstFragmentsToShare.FindByPredicate([&DesiredSharedFragment](const FInstancedStruct& Fragment)
			{
				return Fragment.GetScriptStruct() == DesiredSharedFragment.GetScriptStruct();
			});
		if (ExistingFragment != nullptr)
		{
			*ExistingFragment = MoveTemp(DesiredSharedFragment);
		}
		else
		{
			State.ConstFragmentsToShare.Add(MoveTemp(DesiredSharedFragment));
		}
		return true;
	}
	else
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)")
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
							UE_LOG(LogSceneGraphMass, Warning, TEXT("Deferred add of const shared fragment '%s' failed at flush [%s]")
								, *GetNameSafe(Fragment.GetScriptStruct()), *LexToString(EntityHandle));
						}
					});

				UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Queued add of const shared fragment '%s' to '%s' [%s]")
					, *GetNameSafe(FragmentType)
					, *GetPathNameSafe(Entity)
					, *LexToString(State.EntityHandle));

				return true;
			}

			const bool bResult = EntityManager.AddConstSharedFragmentToEntity(State.EntityHandle
						, EntityManager.GetOrCreateConstSharedFragment(*DesiredSharedFragment.GetScriptStruct(), DesiredSharedFragment.GetMemory()));

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%s const shared fragment '%s' to '%s' [%s]")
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
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Added initialization const shared fragment '%s' for '%s'")
			, *GetNameSafe(DesiredSharedFragment.GetScriptStruct())
			, *GetPathNameSafe(Entity));

		State.ConstFragmentsToShare.Add(MoveTemp(DesiredSharedFragment));
		return true;
	}
	else
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)")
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
							UE_LOG(LogSceneGraphMass, Verbose, TEXT("Deferred removal of const shared fragment '%s' removed nothing at flush [%s]")
								, *GetNameSafe(RemovedType), *LexToString(EntityHandle));
						}
					});

				UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Queued removal of const shared fragment '%s' from '%s' [%s]")
					, *GetNameSafe(FragmentType)
					, *GetPathNameSafe(Entity)
					, *LexToString(State.EntityHandle));

				return true;
			}

			const bool bResult = EntityManager.RemoveConstSharedFragmentFromEntity(State.EntityHandle, FragmentType);

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%s const shared fragment '%s' from '%s' [%s]")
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
		const int32 Index = State.ConstFragmentsToShare.IndexOfByPredicate([FragmentType](const FInstancedStruct& InstancedStruct)
		{
			return InstancedStruct.GetScriptStruct() == FragmentType;
		});

		if (Index != INDEX_NONE)
		{
			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Removed initialization const shared fragment '%s' from '%s'")
				, *GetNameSafe(FragmentType)
				, *GetPathNameSafe(Entity));

			State.ConstFragmentsToShare.RemoveAtSwap(Index);
		}
		return Index != INDEX_NONE;
	}
	else
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - the aggregator is consumed (see ECreationState::Consumed for the possible causes)")
			, __FUNCTION__);
	}

	return false;
}

void Signal(TNotNull<const verse::entity*> Entity, FName SignalName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::Signal);

	// The handle fallback admits the mid-sync-build window: while the creation observers run, the state reads
	// Consumed with the handle set and the entity built.
	// Legacy assigned the handle only after the build, so it dropped those signals;
	// with the up-front reservation they are queued for post-initialization delivery below.
	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr || (!StatePtr->IsLive() && !StatePtr->IsBuildPending() && !StatePtr->EntityHandle.IsSet()))
	{
		UE_CVLOG_UELOG(UE::SceneGraph::Private::ShouldCreateMassEntity(), Entity, LogSceneGraphMass, Error,
			TEXT("%hs: Failed - Called before the Mass entity gets created (or after it got destroyed)"), __FUNCTION__);
		return;
	}

	if (!SignalName.IsValid())
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Error, TEXT("%hs: Entity[%s] Failed - Invalid signal"), __FUNCTION__, *StatePtr->EntityHandle.DebugGetDescription());
		return;
	}

	// A build is in flight: either the deferred Create command has not run yet (BuildPending), or a synchronous
	// build is mid-creation-observers higher up this call stack (Consumed with the handle set).
	// Queue the signal with the initialization signals the build emits after applying the initial values and
	// sparse elements, so listeners observe a fully initialized entity on both build paths.
	// The build owns these signals rather than the deferred-broadcast path below: they die with a canceled
	// build (the pushed lambda only drops them through its built-check) and stay correct if the deferral CVar
	// is flipped off while a build is pending.
	if (!StatePtr->IsLive())
	{
		StatePtr->InitializationSignals.Add(SignalName);

		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%hs: Entity[%s] Queued signal '%s' until the build completes")
			, __FUNCTION__, *StatePtr->EntityHandle.DebugGetDescription(), *SignalName.ToString());
		return;
	}

	UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(Entity->GetWorld());
	if (SignalSubsystem == nullptr)
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Error, TEXT("%hs: Failed - MassSignalSubsystem is missing"), __FUNCTION__);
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

				UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%hs: Entity[%s] Queued signal '%s' until the command flush")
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
		// Redirect the update into the composition the pending build applies, rather than dropping it: AddInitializationFragment is add-if-absent,
		// so the transform captured when the entity initialized is otherwise the one published, however far the entity moved before the build ran.
		if (StatePtr != nullptr && StatePtr->IsAccumulating())
		{
			if (FInstancedStruct* InitialTransform = StatePtr->InitialFragmentValues.FindByPredicate(FStructTypeEqualOperator(FTransformFragment::StaticStruct())))
			{
				InitialTransform->GetMutable<FTransformFragment>().SetTransform(NewGlobalTransform);
			}
			else
			{
				UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
					, TEXT("%hs: dropping the transform - the pending composition carries no FTransformFragment to update")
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

// Publishes per world from a function node in the world's PrePhysics execution phase (see USceneGraphMassSubsystem::Initialize):
// publication precedes the frame's TransformChanged consumers in later Mass phases, including for marks raised by the same frame's OnBeginFrame execution pass.
// Within TG_PrePhysics nothing orders this node against the Mass PrePhysics phase tick function; the IsProcessing skip below covers an overlap.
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
		// The fragment writes below would race the processors; keep the entries queued and publish on the next pass.
		return;
	}
	Queue.EntitiesToSignal.Reset();

	for (const FSceneGraphMassTransformQueue::FEntry& Entry : Queue.Entries)
	{
		const verse::entity* Entity = Entry.Entity.Get();
		if (Entity == nullptr)
		{
			continue;
		}

		// The dirty flag is only cleared when the entry's handle matches the live state:
		// a mismatch means the mark belonged to a previous Mass incarnation of the entity, whose re-creation queued a separate entry carrying the fresh handle.
		// Every cause below leaves the flag to whoever owns it now - a freed state, or the newer entry - so none of them may clear it here.
		FEntityMassState* StatePtr = GetState(Entity);
		if (StatePtr == nullptr || !StatePtr->bTransformDirty || StatePtr->EntityHandle != Entry.EntityHandle)
		{
			continue;
		}
		StatePtr->bTransformDirty = false;

		// IsEntityBuilt guards the check(CurrentArchetype) in GetFragmentDataPtr should the aggregator's live state ever disagree with the manager's.
		if (!EntityManager.IsEntityValid(Entry.EntityHandle) || !EntityManager.IsEntityBuilt(Entry.EntityHandle))
		{
			continue;
		}

		if (FTransformFragment* Fragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(Entry.EntityHandle))
		{
			Fragment->SetTransform(StatePtr->PendingTransform);
			Queue.EntitiesToSignal.Add(Entry.EntityHandle);
		}
	}
	Queue.Entries.Reset();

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
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Error, TEXT("%hs: Failed - MassEntitySubsystem is missing"), __FUNCTION__);
		return {};
	}

	// Temporarily disabled pending fix.
	// The per-frame transform publication no longer goes through here (see MarkTransformDirty); re-enable once the remaining callers are audited.
	// ensureMsgf(MassEntitySubsystem->GetEntityManager().IsProcessing() == false, TEXT("Hitting this ensure indicates that we need to replace this approach to update fragment values."));
	return FMassEntityView::TryMakeView(MassEntitySubsystem->GetEntityManager(), StatePtr->EntityHandle);
}

//~ Lifecycle hooks, invoked by verse::entity ---------------------------------------------------

// Builds the reserved Mass entity in State.EntityHandle from the final accumulated state and emits the queued initialization signals.
// Runs synchronously from EnsureMassEntityCreated when the sync API is allowed, or from the deferred Create command at flush time, where synchronous mutation is sanctioned.
static void BuildReservedMassEntity(FMassEntityManager& EntityManager, const TNotNull<verse::entity*> Entity, FEntityMassState& State)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::BuildReservedMassEntity);

	const FMassEntityHandle EntityHandle = State.EntityHandle;
	const uint32 BuildGeneration = State.BuildGeneration;

	for (const FInstancedStruct& Struct : State.ConstFragmentsToShare)
	{
		if (const UScriptStruct* ScriptStruct = Struct.GetScriptStruct())
		{
			AddConstSharedFragmentToState(State, Entity, EntityManager.GetOrCreateConstSharedFragment(*ScriptStruct, Struct.GetMemory()));
		}
	}
	State.ConstFragmentsToShare.Reset();

	State.ConstSharedFragmentValues.Sort();

	const FMassArchetypeHandle ArchetypeHandle = EntityManager.CreateArchetype(State.Composition, FMassArchetypeCreationParams{"Scene Graph Entity"});

	// The returned creation context is intentionally discarded as an unbound temporary (creation observers fire within the call).
	// Until we get a fix for UE-333172 we can't hold an FCreationContext across the value-setting calls below.
	// TLDR: AutoRTFM transactions adding an extra reference to shared pointers make their behavior inconsistent with non-AutoRTFM builds.
	EntityManager.BatchCreateReservedEntities(ArchetypeHandle, State.ConstSharedFragmentValues, MakeArrayView(&EntityHandle, 1));

	// The build can be refused (the rollback path calling the sync API during processing):
	// release the reservation and leave the aggregator consumed.
	// Only reachable under an automation test scope - outside tests the sync-API check above is a fatal checkf.
	// No creation observer ran on this path, so the State reference is still valid.
	if (!EntityManager.IsEntityBuilt(EntityHandle))
	{
		EntityManager.ReleaseReservedEntity(EntityHandle);
		State.EntityHandle.Reset();
		State.CreationState = FEntityMassState::ECreationState::Consumed;
		return;
	}

	// The creation observers above can reenter SceneGraph teardown for this entity, resetting or replacing
	// the side-table state (State may dangle past this point - do not touch it again).
	// Re-resolve the state and destroy the freshly built entity when this build was disowned (generation bump)
	// or the state no longer owns this handle: the teardown paths assumed an unbuilt handle and could not have destroyed it.
	FEntityMassState* PostCreationStatePtr = GetState(Entity);
	if (PostCreationStatePtr == nullptr
		|| PostCreationStatePtr->BuildGeneration != BuildGeneration
		|| PostCreationStatePtr->EntityHandle != EntityHandle)
	{
		EntityManager.Defer().DestroyEntity(EntityHandle);
		return;
	}
	FEntityMassState& PostCreationState = *PostCreationStatePtr;

	PostCreationState.CreationState = FEntityMassState::ECreationState::Live;

	// Second pass to set initial values on the spawned entity
	EntityManager.SetEntityFragmentValues(EntityHandle, PostCreationState.InitialFragmentValues);

	// Set SparseElements (Tags) that are not handled by the archetype
	EntityManager.AddSparseElementsToEntity(EntityHandle, PostCreationState.Composition.GetOverlap(FMassElementBitSet::GetAllSparseElements()));

	// Snapshot the signals to emit: SignalEntity broadcasts to its listeners in this call stack, and a listener
	// can reenter SceneGraph teardown - destroying the state (and this array) or reallocating it mid-iteration.
	// PostCreationState must not be touched again past this point.
	const TArray<FName> SignalsToEmit = PostCreationState.InitializationSignals;

	UE_SUPPRESS(LogSceneGraphMass, Verbose,
		{
			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%hs: Entity[%s]"), __FUNCTION__, *EntityHandle.DebugGetDescription());
		})

	// Send signals, if any
	if (SignalsToEmit.Num() > 0)
	{
		if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(Entity->GetWorld()))
		{
			for (const FName SignalName : SignalsToEmit)
			{
				SignalSubsystem->SignalEntity(SignalName, EntityHandle);
			}
		}
	}

	TRACE_OBJECT(Entity);
	TRACE_INSTANCE(Entity, EntityHandle.AsNumber(), FObjectTrace::GetObjectId(Entity), FMassEntityHandle::StaticStruct()
		, FString::Printf(TEXT("Entity[%d:%d]"), EntityHandle.Index, EntityHandle.SerialNumber));
}

void EnsureMassEntityCreated(TNotNull<verse::entity*> Entity)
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

	// Mark the aggregator as consumed regardless of whether a Mass entity ends up being created,
	// so that subsequent contributions take the ignore path instead of re-accumulating.
	State.CreationState = FEntityMassState::ECreationState::Consumed;

	if (!UE::SceneGraph::Private::ShouldCreateMassEntity())
	{
		return;
	}

	// Not adding root entity to Mass for now as they are not required and might allocate pages in Mass even if there are no children.
	if (Entity->IsRootEntity())
	{
		return;
	}

	UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld());
	if (EntitySubsystem == nullptr)
	{
		return;
	}

	// Seed the back-pointer fragment so each Mass entity carries a reference to its owning verse::entity.
	AddInitializationFragmentToState(State, Entity, FInstancedStruct::Make(FVerseEntityFragment(Entity)));

	FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

	// Reserve the handle immediately in both paths: reservation is allowed during processing,
	// and the handle is stable across the (possibly deferred) build, so dependent state can key off it right away.
	State.EntityHandle = EntityManager.ReserveEntity();
	if (!State.EntityHandle.IsSet())
	{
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
				FEntityMassState* PendingState = PendingEntity ? GetState(PendingEntity) : nullptr;
				if (PendingState == nullptr
					|| !PendingState->IsBuildPending()
					|| PendingState->BuildGeneration != BuildGeneration
					|| PendingState->EntityHandle != EntityHandle)
				{
					if (Manager.IsEntityValid(EntityHandle) && !Manager.IsEntityBuilt(EntityHandle))
					{
						Manager.ReleaseReservedEntity(EntityHandle);
					}
					return;
				}

				BuildReservedMassEntity(Manager, PendingEntity, *PendingState);
			});
		return;
	}

	BuildReservedMassEntity(EntityManager, Entity, State);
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
			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%hs: Entity[%s] canceled in-flight build"), __FUNCTION__, *State.EntityHandle.DebugGetDescription());
		})

		++State.BuildGeneration;
		State.EntityHandle.Reset();
		State.CreationState = FEntityMassState::ECreationState::Consumed;

		// Same reason as the live branch below: the queue entry stops matching the handle reset above, so the flush skips it without clearing this flag,
		// and a stuck flag would block every future re-queue for this entity.
		State.bTransformDirty = false;
	}
	else if (State.EntityHandle.IsSet())
	{
		if (const UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			UE_SUPPRESS(LogSceneGraphMass, Verbose,
			{
				UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%hs: Entity[%s]"), __FUNCTION__, *State.EntityHandle.DebugGetDescription());
			})

			EntitySubsystem->GetEntityManager().Defer().DestroyEntity(State.EntityHandle);
		}

		TRACE_INSTANCE_LIFETIME_END(Entity, State.EntityHandle.AsNumber());
		State.EntityHandle.Reset();
		State.CreationState = FEntityMassState::ECreationState::Consumed;

		// Drop any pending transform publication: its queue entry no longer matches the (now reset) handle and the flush will skip it without touching this flag.
		State.bTransformDirty = false;
	}

	// Clear the teardown flag so element-removal calls behave normally again if the owning entity is later re-added to the scene and a fresh Mass entity is created.
	State.bPendingDestroy = false;
}

void ResetMassState(TNotNull<verse::entity*> Entity)
{
	GEntityMassStates.Remove(Entity);
}

} // namespace UE::SceneGraphAPI::Mass

FSceneGraphMassTransformQueue::~FSceneGraphMassTransformQueue()
{
	// Release is idempotent, so the owner's earlier explicit call (timed before the phases are destroyed) stays the primary path.
	Release();
}

void FSceneGraphMassTransformQueue::Release()
{
	// Clears the per-entity dirty flags the entries hold; abandoning them would silence those entities' publication forever.
	UE::SceneGraphAPI::Mass::ReleaseDirtyTransformEntries(*this);

	// Tolerates an execution manager that is already gone at shutdown.
	if (FExecutionManager* ExecutionManager = FExecutionManager::TryGet())
	{
		ExecutionManager->Unregister(PublicationNode);
	}
}
