// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMassHelper.h"

#include "Engine/World.h"
#include "Entity.h"
#include "EntityCommonFragments.h"
#include "MassCommandBuffer.h"
#include "MassEntitySubsystem.h"
#include "MassEntityView.h"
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
} // UE::SceneGraph::Private

/**
 * Per-entity Mass aggregator state, owned by verse::entity and accessed through the helper API
 * declared in EntityMassHelper.h. Allocated on demand on the first contribution and freed when the
 * entity is uninitialized or destroyed.
 */
struct FEntityMassState
{
	/** Handle of the Mass entity created to represent the SceneGraph entity. */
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

	/**
	 * True once Mass entity creation has been attempted for the owning entity (i.e., it has been added
	 * to the scene), even if no Mass entity was actually created (root entity, or creation disabled).
	 * Before this is set, contributions accumulate into the pending composition; afterwards they either
	 * mutate the live entity (when EntityHandle is set) or are ignored.
	 */
	bool bCreationConsumed = false;
};

/**
 * Per-entity Mass state, stored in a side table keyed by the owning entity rather than as a member on
 * verse::entity — entities that never participate in Mass cost nothing. Entries are created lazily on the
 * first contribution (only while Mass is enabled) and removed explicitly on entity teardown (ResetMassState),
 * or automatically when the owning UObject is destroyed (the FUObjectDeleteListener backstop below).
 *
 * Keyed by UObjectBase* so entity pointers upcast implicitly and NotifyUObjectDeleted needs no downcast.
 * Registration mirrors FUObjectAnnotationSparse: the listener is registered only while the map is non-empty
 * (so when Mass is disabled the map stays empty and the listener is never registered), and the registration
 * lock is always taken before the map lock — matching the object-destruction lock order to avoid deadlock.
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
	if (!State.bCreationConsumed && Entity->IsInScene())
	{
		EnsureMassEntityCreated(Entity);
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
	if (State.EntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			EntitySubsystem->GetMutableEntityManager().AddTagToEntity(State.EntityHandle, DesiredTagType);

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Added tag '%s' to '%s' [%s]")
				, *GetNameSafe(DesiredTagType)
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));
		}
	}
	// Entity not created yet so we add the tag to the composition
	else if (!State.bCreationConsumed)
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
			, TEXT("%hs: ignoring the call - entity is not configured to create a Mass entity (e.g., bCreateMassEntity is set to 'false')")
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

	// MassEntity already created
	if (State.EntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			EntitySubsystem->GetMutableEntityManager().RemoveTagFromEntity(State.EntityHandle, TagTypeToRemove);

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Removed tag '%s' from '%s' [%s]")
				, *GetNameSafe(TagTypeToRemove)
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));
		}
	}
	// Entity not created yet so we remove the tag from the composition
	else if (!State.bCreationConsumed)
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
			, TEXT("%hs: ignoring the call - entity is not configured to create a Mass entity (e.g., bCreateMassEntity is set to 'false')")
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
	if (State.EntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			EntitySubsystem->GetMutableEntityManager().AddFragmentInstanceListToEntity(State.EntityHandle, { FInstancedStruct{Fragment} });

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Added fragment instance '%s' to '%s' [%s]")
				, *GetNameSafe(Fragment.GetScriptStruct())
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));
		}
	}
	// Entity not created yet so we add the fragment to the composition
	else if (!State.bCreationConsumed)
	{
		AddInitializationFragmentToState(State, Entity, Fragment);
	}
	else
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - entity is not configured to create a Mass entity (e.g., bCreateMassEntity is set to 'false')")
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

	// MassEntity already created — remove all elements in a single archetype change
	if (State.EntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			FMassArchetypeCompositionDescriptor Descriptor;
			for (const UScriptStruct* ElementType : ElementTypes)
			{
				Descriptor.Add(ElementType);
			}
			EntitySubsystem->GetMutableEntityManager().RemoveCompositionFromEntity(State.EntityHandle, Descriptor);

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("Removed %d elements from '%s' [%s]")
				, ElementTypes.Num()
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));
		}
	}
	// Entity not created yet so we remove from the pending composition
	else if (!State.bCreationConsumed)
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
				// Tags and other element types — remove from composition directly
				State.Composition.Remove(ElementType);
			}
		}
	}
	else
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose
			, TEXT("%hs: ignoring the call - entity is not configured to create a Mass entity (e.g., bCreateMassEntity is set to 'false')")
			, __FUNCTION__);
	}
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
	if (State.EntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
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
	else if (!State.bCreationConsumed)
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
			, TEXT("%hs: ignoring the call - entity is not configured to create a Mass entity (e.g., bCreateMassEntity is set to 'false')")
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
	if (State.EntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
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
	else if (!State.bCreationConsumed)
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
			, TEXT("%hs: ignoring the call - entity is not configured to create a Mass entity (e.g., bCreateMassEntity is set to 'false')")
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

	// MassEntity already created
	if (State.EntityHandle.IsSet())
	{
		if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld()))
		{
			const bool bResult = EntitySubsystem->GetMutableEntityManager().RemoveConstSharedFragmentFromEntity(State.EntityHandle, FragmentType);

			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%s const shared fragment '%s' from '%s' [%s]")
				, bResult ? TEXT("Removed") : TEXT("Failed to remove")
				, *GetNameSafe(FragmentType)
				, *GetPathNameSafe(Entity)
				, *LexToString(State.EntityHandle));

			return bResult;
		}
	}
	// Entity not created yet so we remove the fragment if it was queued
	else if (!State.bCreationConsumed)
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
			, TEXT("%hs: ignoring the call - entity is not configured to create a Mass entity (e.g., bCreateMassEntity is set to 'false')")
			, __FUNCTION__);
	}

	return false;
}

void Signal(TNotNull<const verse::entity*> Entity, FName SignalName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::Signal);

	const FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr || !StatePtr->EntityHandle.IsSet())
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

	UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(Entity->GetWorld());
	if (SignalSubsystem == nullptr)
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Error, TEXT("%hs: Failed - MassSignalSubsystem is missing"), __FUNCTION__);
		return;
	}

	SignalSubsystem->SignalEntity(SignalName, StatePtr->EntityHandle);
}

FMassEntityView GetEntityView(TNotNull<const verse::entity*> Entity)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::GetEntityView);

	const FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr || !StatePtr->EntityHandle.IsSet())
	{
		// Intentionally not reporting an error since caller should test the validity of the view before using it
		return {};
	}

	const UMassEntitySubsystem* MassEntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(Entity->GetWorld());
	if (MassEntitySubsystem == nullptr)
	{
		UE_VLOG_UELOG(Entity, LogSceneGraphMass, Error, TEXT("%hs: Failed - MassEntitySubsystem is missing"), __FUNCTION__);
		return {};
	}

	// Temporarily disabled pending fix
	// ensureMsgf(MassEntitySubsystem->GetEntityManager().IsProcessing() == false, TEXT("Hitting this ensure indicates that we need to replace this approach to update fragment values."));
	return FMassEntityView(MassEntitySubsystem->GetEntityManager(), StatePtr->EntityHandle);
}

//~ Lifecycle hooks, invoked by verse::entity ---------------------------------------------------

void EnsureMassEntityCreated(TNotNull<verse::entity*> Entity)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SceneGraphMass::EnsureMassEntityCreated);

	FEntityMassState* StatePtr = GetState(Entity);
	if (StatePtr == nullptr)
	{
		return;
	}
	FEntityMassState& State = *StatePtr;

	// Mark the aggregator as consumed regardless of whether a Mass entity ends up being created,
	// so that subsequent contributions take the live-mutation / ignore path instead of re-accumulating.
	State.bCreationConsumed = true;

	if (State.EntityHandle.IsSet())
	{
		return;
	}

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

	TArray<FMassEntityHandle> SpawnedEntities;
	EntityManager.BatchCreateEntities(ArchetypeHandle, State.ConstSharedFragmentValues, 1, SpawnedEntities);
	if (SpawnedEntities.Num() != 1)
	{
		return;
	}

	State.EntityHandle = SpawnedEntities[0];

	// Second pass to set initial values on all spawned entities
	// Note that until we get a fix for UE-333172 we can't use FCreationContext here.
	// TLDR: AutoRTFM transaction adding an extra reference to shared pointers makes
	// their behavior inconsistent with non-AutoRTFM builds.
	EntityManager.SetEntityFragmentValues(State.EntityHandle, State.InitialFragmentValues);

	// Set SparseElements (Tags) that are not handled by the archetype
	EntityManager.AddSparseElementsToEntity(State.EntityHandle, State.Composition.GetOverlap(FMassElementBitSet::GetAllSparseElements()));

	UE_SUPPRESS(LogSceneGraphMass, Verbose,
		{
			UE_VLOG_UELOG(Entity, LogSceneGraphMass, Verbose, TEXT("%hs: Entity[%s]"), __FUNCTION__, *State.EntityHandle.DebugGetDescription());
		})

	// Send signals, if any
	if (State.InitializationSignals.Num() > 0)
	{
		if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(Entity->GetWorld()))
		{
			for (const FName SignalName : State.InitializationSignals)
			{
				SignalSubsystem->SignalEntity(SignalName, State.EntityHandle);
			}
		}
	}

	TRACE_OBJECT(Entity);
	TRACE_INSTANCE(Entity, State.EntityHandle.AsNumber(), FObjectTrace::GetObjectId(Entity), FMassEntityHandle::StaticStruct(), FString::Printf(TEXT("Entity[%d:%d]"), State.EntityHandle.Index, State.EntityHandle.SerialNumber));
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

	if (State.EntityHandle.IsSet())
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
	}
}

void ResetMassState(TNotNull<verse::entity*> Entity)
{
	GEntityMassStates.Remove(Entity);
}

} // namespace UE::SceneGraphAPI::Mass
