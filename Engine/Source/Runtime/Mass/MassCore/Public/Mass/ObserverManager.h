// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityHandle.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/ModuleUnloadTypes.h"
#include "Misc/Fork.h"
#include "ObserverManager.generated.h"

#define UE_API MASSCORE_API

struct FMassObserverExecutionContext;
struct FMassEntityManager;
struct FMassArchetypeEntityCollection;
class UMassProcessor;
class UMassObserverProcessor;
namespace UE::Mass
{
	struct FProcessingContext;
	namespace ObserverManager
	{
		struct FDeprecationHelper;
		struct FBufferedNotificationExecutioner;
		struct FBufferedCreationNotificationExecutioner;

		struct FBufferedNotification;
		struct FCreationNotificationHandle;
		struct FObserverLock;
		struct FCreationContext;
	} // namespace ObserverManager
} // namespace UE::Mass

/**
 * A wrapper type for a TMap to support having array-of-maps UPROPERTY members in FMassObserverManager
 */
USTRUCT()
struct FMassObserversMap
{
	GENERATED_BODY()

	// a helper accessor simplifying access while still keeping Container private
	TMap<TObjectPtr<const UScriptStruct>, FMassRuntimePipeline>& operator*()
	{
		return Container;
	}

	void DebugAddUniqueProcessors(TArray<const UMassProcessor*>& OutProcessors) const;

private:
	UPROPERTY()
	TMap<TObjectPtr<const UScriptStruct>, FMassRuntimePipeline> Container;
};

/**
 * A type that encapsulates logic related to notifying interested parties of entity composition changes. Upon creation it
 * reads information from UMassObserverRegistry and instantiates processors interested in handling given fragment
 * type addition or removal.
 */
USTRUCT()
struct FMassObserverManager
{
	GENERATED_BODY()

	/** convenience aliases */
	using FObserverLock = UE::Mass::ObserverManager::FObserverLock;
	using FBufferedNotification = UE::Mass::ObserverManager::FBufferedNotification;
	using FCreationNotificationHandle = UE::Mass::ObserverManager::FCreationNotificationHandle;
	using FCreationContext = UE::Mass::ObserverManager::FCreationContext;

	/** Required by the reflection machinery; creates a non-functional instance bound to an inert dummy manager. */
	UE_DEPRECATED_FORGAME(5.9, "FMassObserverManager's default constructor no longer binds to the default UMassEntitySubsystem's"
		" entity manager and the resulting instance is non-functional. Construct with the owning FMassEntityManager instead.")
	UE_API FMassObserverManager();

	/** Belt-and-braces mirror of DeInitialize's ledger unregistration; unregistering a reset handle is a no-op. */
	UE_API ~FMassObserverManager();

	FMassEntityManager& GetEntityManager();

	bool HasObserversForBitSet(const FMassElementBitSet& InQueriedBitSet, const EMassObservedOperation Operation) const
	{
		return (InQueriedBitSet.IsEmpty() == false) && ObservedElements[static_cast<uint8>(Operation)].HasAny(InQueriedBitSet);
	}

	bool HasObserversForComposition(const FMassElementBitSet& InQueriedBitSet, const EMassObservedOperation Operation) const
	{
		return HasObserversForBitSet(InQueriedBitSet, Operation);
	}

	bool HasObserversForComposition(const FMassArchetypeCompositionDescriptor& Composition, const EMassObservedOperation Operation) const
	{
		return HasObserversForBitSet(Composition.GetElementsBitSet(), Operation);
	}

	/** @return whether there are observers watching affected elements */
	UE_API bool OnPostEntitiesCreated(const FMassArchetypeEntityCollection& EntityCollection);

	/** @return whether there are observers watching affected elements */
	UE_API bool OnPostEntityCreated(const FMassEntityHandle Entity, const FMassElementBitSet& ElementsBitSet);

	bool OnPostEntityCreated(const FMassEntityHandle Entity, const FMassArchetypeCompositionDescriptor& Composition)
	{
		return OnPostEntityCreated(Entity, Composition.GetElementsBitSet());
	}

	/** @return whether there are observers watching affected elements */
	UE_API bool OnPreEntitiesDestroyed(const FMassArchetypeEntityCollection& EntityCollection);

	/** @return whether there are observers watching affected elements */
	UE_API bool OnPreEntitiesDestroyed(UE::Mass::FProcessingContext& ProcessingContext, const FMassArchetypeEntityCollection& EntityCollection);

	/** @return whether there are observers watching affected elements */
	UE_API bool OnPreEntityDestroyed(const FMassEntityHandle Entity, const FMassElementBitSet& ElementsBitSet);

	bool OnPreEntityDestroyed(const FMassArchetypeCompositionDescriptor& ArchetypeComposition, const FMassEntityHandle Entity)
	{
		return OnPreEntityDestroyed(Entity, ArchetypeComposition.GetElementsBitSet());
	}

	/** @return whether there are observers watching affected elements */
	bool OnPostCompositionAdded(const FMassEntityHandle Entity, const FMassElementBitSet& CompositionBitSet)
	{
		return OnCompositionChanged(Entity, CompositionBitSet, EMassObservedOperation::AddElement);
	}

	/** @return whether there are observers watching affected elements */
	bool OnPreCompositionRemoved(const FMassEntityHandle Entity, const FMassElementBitSet& CompositionBitSet)
	{
		return OnCompositionChanged(Entity, CompositionBitSet, EMassObservedOperation::RemoveElement);
	}

	/** @return whether there are observers watching affected elements */
	bool OnPostCompositionAdded(const FMassEntityHandle Entity, const FMassArchetypeCompositionDescriptor& Composition)
	{
		return OnPostCompositionAdded(Entity, Composition.GetElementsBitSet());
	}

	/** @return whether there are observers watching affected elements */
	bool OnPreCompositionRemoved(const FMassEntityHandle Entity, const FMassArchetypeCompositionDescriptor& Composition)
	{
		return OnPreCompositionRemoved(Entity, Composition.GetElementsBitSet());
	}

protected:
	/**
	 * helper struct for holding either a single entity handle or an archetype collection reference.
	 * The type is highly transient, do not store instances of it. Its only function is to
	 * allow us to have a single OnCompositionChange implementation rather than having two separate
	 * implementations, one for entity handle, the other for archetype collection.
	 */
	struct FCollectionRefOrHandle
	{
		UE_NONCOPYABLE(FCollectionRefOrHandle);

		static FMassArchetypeEntityCollection DummyCollection;
		explicit FCollectionRefOrHandle(FMassEntityHandle InEntityHandle)
			: EntityHandle(InEntityHandle)
			, EntityCollection(DummyCollection)
		{
		}

		explicit FCollectionRefOrHandle(const FMassArchetypeEntityCollection& InEntityCollection)
			: EntityCollection(InEntityCollection)
		{
		}

		FMassEntityHandle EntityHandle;
		const FMassArchetypeEntityCollection& EntityCollection;
	};
	UE_API bool OnCompositionChanged(FCollectionRefOrHandle&& EntityCollection, const FMassElementBitSet& Composition
		, const EMassObservedOperation Operation, UE::Mass::FProcessingContext* ProcessingContext = nullptr);

public:
	bool OnCompositionChanged(const FMassArchetypeEntityCollection& EntityCollection, const FMassArchetypeCompositionDescriptor& Composition
		, const EMassObservedOperation Operation, UE::Mass::FProcessingContext* ProcessingContext = nullptr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_OnCompositionChanged_Collection);
		return OnCompositionChanged(FCollectionRefOrHandle(EntityCollection), Composition.GetElementsBitSet(), Operation, ProcessingContext);
	}

	bool OnCompositionChanged(FMassEntityHandle EntityHandle, const FMassArchetypeCompositionDescriptor& Composition
		, const EMassObservedOperation Operation, UE::Mass::FProcessingContext* ProcessingContext = nullptr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassObserver_OnCompositionChanged_Entity);
		return OnCompositionChanged(FCollectionRefOrHandle(EntityHandle), Composition.GetElementsBitSet(), Operation, ProcessingContext);
	}

	template<typename T, typename U = std::decay_t<T>> requires (std::is_same_v<U, FMassFragmentBitSet> || std::is_same_v<U, FMassTagBitSet>)
	bool OnCompositionChanged(const FMassArchetypeEntityCollection& EntityCollection, T&& BitSet
		, const EMassObservedOperation Operation, UE::Mass::FProcessingContext* ProcessingContext = nullptr)
	{
		return OnCompositionChanged(EntityCollection, FMassElementBitSet(MoveTemp(BitSet)), Operation, ProcessingContext);
	}

	template<typename T, typename U = std::decay_t<T>> requires (std::is_same_v<U, FMassFragmentBitSet> || std::is_same_v<U, FMassTagBitSet>)
	bool OnCompositionChanged(const FMassEntityHandle Entity, T&& BitSet
		, const EMassObservedOperation Operation, UE::Mass::FProcessingContext* ProcessingContext = nullptr)
	{
		return OnCompositionChanged(Entity, FMassElementBitSet(MoveTemp(BitSet)), Operation, ProcessingContext);
	}

	UE_API void AddObserverInstance(TNotNull<const UScriptStruct*> ElementType, EMassObservedOperationFlags OperationFlags, TNotNull<UMassProcessor*> ObserverProcessor);
	UE_API void AddObserverInstance(const UScriptStruct& ElementType, EMassObservedOperation Operation, UMassProcessor& ObserverProcessor);
	UE_API void AddObserverInstance(TNotNull<UMassObserverProcessor*> ObserverProcessor);
	UE_API void RemoveObserverInstance(TNotNull<UMassObserverProcessor*> ObserverProcessor);
	UE_API void RemoveObserverInstance(TNotNull<const UScriptStruct*> ElementType, EMassObservedOperationFlags OperationFlags, TNotNull<UMassProcessor*> ObserverProcessor);
	UE_API void RemoveObserverInstance(const UScriptStruct& ElementType, EMassObservedOperation Operation, UMassProcessor& ObserverProcessor);

	UE_API void ReleaseCreationHandle(UE::Mass::ObserverManager::FCreationNotificationHandle InCreationNotificationHandle);

	UE_API void DebugGatherUniqueProcessors(TArray<const UMassProcessor*>& OutProcessors) const;

	int32 DebugGetNotificationsInFlightCount() const
	{
		return NotificationsInFlightCount;
	}

	/** Test entry to the deadline path's ApplyParkedUnloadSweep. */
	void DebugApplyParkedUnloadSweep()
	{
		ApplyParkedUnloadSweep();
	}

	/**
	 * @return true while at least one FObserverLock (or its FCreationContext wrapper) is alive, meaning observer
	 *	notifications are being buffered and will only fire once the last lock holder goes out of scope.
	 */
	bool IsLocked() const
	{
		return ActiveObserverLock.IsValid();
	}

protected:
	friend FMassEntityManager;
	UE_API explicit FMassObserverManager(FMassEntityManager& Owner);

	UE_API void Initialize();
	UE_API void DeInitialize();

	friend UE::Mass::ObserverManager::FBufferedNotificationExecutioner;
	friend UE::Mass::ObserverManager::FBufferedCreationNotificationExecutioner;

	static UE_API void HandleElementsImpl(UE::Mass::FProcessingContext& ProcessingContext, TConstArrayView<FMassArchetypeEntityCollection> EntityCollections
		, FMassObserverExecutionContext&& ObserverContext, FMassObserversMap& HandlersContainer);

	/** Coalesces all the elements observed in all the collections and executes all the observers at once */
	UE_API bool OnCollectionsCreatedImpl(UE::Mass::FProcessingContext& ProcessingContext, TConstArrayView<FMassArchetypeEntityCollection> EntityCollections);

	UE_API void OnPostFork(EForkProcessRole);

	/**
	 * The manifest participant's serve: runs the eager bit scrub, then applies the pipeline prune or parks it
	 * while an observer lock or notification is in flight.
	 */
	UE_API UE::Mass::EModuleUnloadDisposition OnModuleUnloadManifest(const UE::Mass::FModuleUnloadManifest& Manifest);

	/** The participant's parked-work deadline: applies the parked prune regardless of in-flight notifications. */
	UE_API void OnModuleUnloadDeadline(UE::Mass::EModuleUnloadDeadline Reason);

	/**
	 * Prunes the observer pipelines of the manifest's dead types and observer classes and drops entries left
	 * empty. Deferrable: ScrubUnloadedObservedState already cleared the bits readers key on, and
	 * ResumeExecution re-intersects buffered replays.
	 */
	UE_API void SweepUnloadedObservers(const UE::Mass::FModuleUnloadManifest& Manifest);

	/**
	 * Clears the observed-type bits of the manifest's dead types so no later notification selects a dying
	 * observed type. Must run while the dying types are still valid. Buffered notifications are left to
	 * ResumeExecution's re-intersect. A dying observer class on a surviving type keeps its pipeline slot until
	 * the parked prune applies.
	 */
	UE_API void ScrubUnloadedObservedState(const UE::Mass::FModuleUnloadManifest& Manifest);

	/** Applies and clears the parked unload manifest, if any, and tells the ledger. */
	UE_API void ApplyParkedUnloadSweep();

	/** ApplyParkedUnloadSweep gated on the quiet point: both LocksCount and NotificationsInFlightCount zero, on the game thread. */
	UE_API void TryApplyParkedUnloadSweep();

	UE_API TSharedRef<FObserverLock> GetOrMakeObserverLock();
	TSharedPtr<FObserverLock> GetObserverLock() const;
	UE_API TSharedRef<FCreationContext> GetOrMakeCreationContext();
	UE_API TSharedRef<FCreationContext> GetOrMakeCreationContext(TConstArrayView<FMassEntityHandle> ReservedEntities, FMassArchetypeEntityCollection&& EntityCollection);
	TSharedPtr<FCreationContext> GetCreationContext() const;

	//-----------------------------------------------------------------------------
	// Observers locking logic
	//-----------------------------------------------------------------------------
	friend FObserverLock;

	/**
	 * Resumes observer triggering. All notifications collected in lock's BufferedNotifications will be processed at this point.
	 *
	 * Note that due to all the notifications being sent our are being sent post-factum the "OnPreRemove"
	 * observers won't be able to access the data being removed, since the remove operation has already been performed.
	 * All the instances of removal-observers being triggered will be logged.
	 *
	 * Intended to be called automatically by ~FObserverLock
	 */
	UE_API void ResumeExecution(FObserverLock& LockBeingReleased);

	/**
	 * Never access directly, use GetOrMakeObserverLock or GetOrMakeCreationContext instead.
	 * The Mass Processing Phase synchronously creates a lock before dispatching parallel mass tasks
	 * Lock should be thread-safe for creation, fetching, and adding items.
	 */
	TWeakPtr<FObserverLock> ActiveObserverLock;
	int32 LocksCount = 0;
	TWeakPtr<FCreationContext> ActiveCreationContext;

	/**
	 * Depth of in-flight observer notifications, from the ObservedElements read through the HandleElementsImpl
	 * walk, ResumeExecution's buffered replays included. The unload participant parks its pipeline prune while
	 * non-zero. The deprecated static HandleElementsImpl and FDeprecationHelper paths do not increment it, so a
	 * broadcast reached through them applies the sweep immediately. Game-thread-only.
	 */
	int32 NotificationsInFlightCount = 0;

	/**
	 * RAII depth guard for NotificationsInFlightCount: increments on construction, decrements and runs the
	 * quiet-point apply on destruction. Construction ensures the game thread - the counter is unsynchronized.
	 */
	struct FNotificationScope
	{
		UE_NONCOPYABLE(FNotificationScope);
		UE_API explicit FNotificationScope(FMassObserverManager& InOwner);
		UE_API ~FNotificationScope();
		FMassObserverManager& Owner;
	};

	FMassElementBitSet ObservedElements[static_cast<uint8>(EMassObservedOperation::MAX)];

	UPROPERTY()
	FMassObserversMap ElementObservers[static_cast<uint8>(EMassObservedOperation::MAX)];

	UE::Mass::FModuleUnloadParticipantHandle UnloadParticipantHandle;

	/**
	 * The unload manifest(s) parked while a lock or notification was in flight, merged across events. Applied
	 * at the next quiet point or at the ledger's parked-work deadline. Game-thread only.
	 */
	TUniquePtr<UE::Mass::FModuleUnloadManifest> ParkedUnloadManifest;

	/**
	 * The owning EntityManager. No need for it to be a UPROPERTY since by design we don't support creation of
	 * FMassObserverManager outside a FMassEntityManager instance. Reflection-created default instances bind
	 * to a shared, inert, never-initialized dummy manager instead (see the default constructor).
	 */
	FMassEntityManager& EntityManager;

#if WITH_MASSENTITY_DEBUG
	uint32 LockedNotificationSerialNumber = 1;
	uint32 DebugNonTrivialResumeExecutionCount = 0;
#endif // WITH_MASSENTITY_DEBUG

protected:
	UE_DEPRECATED(5.7, "Use the implementation with the FMassObserverExecutionContext parameter")
	static void HandleElementsImpl(UE::Mass::FProcessingContext& ProcessingContext, TConstArrayView<FMassArchetypeEntityCollection> EntityCollections
		, TArrayView<const UScriptStruct*> ObservedTypes, FMassObserversMap& HandlersContainer);
	UE_DEPRECATED(5.7, "Use the HandleElementsImpl implementation with the FMassObserverExecutionContext parameter")
	static void HandleFragmentsImpl(UE::Mass::FProcessingContext& ProcessingContext, const FMassArchetypeEntityCollection& EntityCollection
		, TArrayView<const UScriptStruct*> ObservedTypes, FMassObserversMap& HandlersContainer);

	UE_DEPRECATED(5.7, "Rvalue ref implementation is no longer available, it didn't do anything special. Please use the other OnCollectionsCreatedImpl implementation instead.")
	UE_API bool OnCollectionsCreatedImpl(UE::Mass::FProcessingContext& ProcessingContext, TArray<FMassArchetypeEntityCollection>&& EntityCollections);

	friend UE::Mass::ObserverManager::FDeprecationHelper;
};

template<>
struct TStructOpsTypeTraits<FMassObserverManager> : public TStructOpsTypeTraitsBase2<FMassObserverManager>
{
	enum
	{
		WithCopy = false,
	};
};

//----------------------------------------------------------------------//
// inlines
//----------------------------------------------------------------------//
inline FMassEntityManager& FMassObserverManager::GetEntityManager()
{
	return EntityManager;
}

inline TSharedPtr<FMassObserverManager::FObserverLock> FMassObserverManager::GetObserverLock() const
{
	return ActiveObserverLock.Pin();
}

inline TSharedPtr<FMassObserverManager::FCreationContext> FMassObserverManager::GetCreationContext() const
{
	return ActiveCreationContext.Pin();
}

#undef UE_API
