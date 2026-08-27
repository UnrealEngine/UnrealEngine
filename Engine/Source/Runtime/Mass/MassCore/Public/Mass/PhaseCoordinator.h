// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "UObject/GCObject.h"
#include "UObject/StrongObjectPtr.h"
#include "Containers/MpscQueue.h"
#include "Misc/NotNull.h"
#include "Templates/SubclassOf.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/Processor.h"
#include "Mass/ProcessorDependencySolver.h"
#include "Mass/ProcessingQueue.h"
#include "Mass/ObserverManager.h"

#define UE_API MASSCORE_API

class UMassProcessor;
class UMassCompositeProcessor;
struct FMassEntityManager;
struct FMassArchetypeHandle;

namespace UE::Mass
{

DECLARE_MULTICAST_DELEGATE_OneParam(FOnPhaseEvent, const float /*DeltaSeconds*/);

/**
 * Opaque identifier of a phase registered with an FPhaseCoordinator. Handles are only meaningful for the
 * coordinator that issued them - each carries its issuer's serial, and coordinator entry points reject
 * handles issued by a different coordinator instance.
 */
struct FPhaseHandle
{
	FPhaseHandle() = default;

	/**
	 * True for any handle a coordinator ever issued; only distinguishes issued handles from default-constructed
	 * ones. Whether the handle is still current for its issuer (matching owner serial, index in range) is the
	 * issuing coordinator's judgment - its entry points perform that validation.
	 */
	bool IsValid() const
	{
		return Index != INDEX_NONE;
	}
	int32 GetIndex() const
	{
		return Index;
	}

	bool operator==(const FPhaseHandle& Other) const
	{
		return Index == Other.Index && OwnerSerial == Other.OwnerSerial;
	}
	bool operator!=(const FPhaseHandle& Other) const
	{
		return !(*this == Other);
	}

private:
	friend struct FPhaseCoordinator;
	FPhaseHandle(const int32 InIndex, const uint32 InOwnerSerial)
		: Index(InIndex), OwnerSerial(InOwnerSerial)
	{
	}

	int32 Index = INDEX_NONE;
	uint32 OwnerSerial = 0;
};

/**
 * Registration-time description of a processing phase: a named, independently triggerable unit of processor
 * execution. When a phase runs is its driver's business - the world driver (FMassProcessingPhaseManager in
 * MassEntity) binds the canonical phases to level-tick functions, while custom phases can be driven by
 * arbitrary code calling FPhaseCoordinator::ExecutePhase.
 */
struct FPhaseDescriptor
{
	FName Name;

	/** Class of the composite processor hosting the phase's processor graph; null falls back to UMassCompositeProcessor. */
	TSubclassOf<UMassCompositeProcessor> GroupClass;

	/**
	 * The well-known phase this descriptor represents, when it does. MAX for custom phases. Stamped on the
	 * phase's composite processor (processor bookkeeping and debug output key on it); carries no scheduling
	 * meaning to the coordinator itself.
	 */
	EMassProcessingPhase WellKnownPhase = EMassProcessingPhase::MAX;

	/**
	 * Seed processors (typically CDOs) the phase's graph gets built from. The caller keeps these reachable
	 * until Initialize/RegisterPhase returns; the coordinator references them from registration on.
	 */
	TArray<UMassProcessor*> SeedProcessors;

	/**
	 * Whether the phase's processor graph may get dispatched through the parallel path. Phases registered
	 * with `false` always run single-threaded; phases registered with `true` follow the global
	 * `mass.FullyParallel` console variable.
	 */
	bool bRunInParallelMode = true;

	/**
	 * Cycle markers: pending pause toggles latch at cycle boundaries so that a whole cycle either runs or gets
	 * skipped consistently (resume applies at the cycle-start phase's start, pause at the cycle-end phase's
	 * end). At most one phase per coordinator may carry each marker, and the markers only work as a pair - a
	 * phase set declaring just one of them (or none) latches pending toggles at the start of the next executed
	 * phase instead.
	 */
	bool bIsCycleStart = false;
	bool bIsCycleEnd = false;
};

/**
 * Builds a phase's processor graph: merges the seed processors, surviving pruned processors, and the phase's
 * dynamic processors into the composite, resolves dependencies, and configures the execution graph.
 */
struct FPhaseProcessorConfigurationHelper
{
	FPhaseProcessorConfigurationHelper(UMassCompositeProcessor& InOutPhaseProcessor
			, TConstArrayView<TObjectPtr<UMassProcessor>> InSeedProcessors, UObject& InProcessorOuter)
		: PhaseProcessor(InOutPhaseProcessor), SeedProcessors(InSeedProcessors), ProcessorOuter(InProcessorOuter)
	{
	}

	/**
	 * @param DynamicProcessors processors to slot into this phase's graph - already filtered to this phase
	 * @param InOutRemovedDynamicProcessors processors unregistered since the previous graph build. Entries this
	 *	build consumes (removed from the merged pipeline, or already stale) get dropped from the array; entries
	 *	not present in this phase's pipeline stay, for another phase's build to consume.
	 * @param InExecutionFlags provide EProcessorExecutionFlags::None to let underlying code decide
	 * @param InOutOptionalResult the previous build's solver result: its pruned-processor instances get merged
	 *	back into the candidate set, then it is reset and repopulated with this build's result. Not optional here,
	 *	despite the name.
	 */
	UE_API void Configure(TArrayView<UMassProcessor* const> DynamicProcessors
		, TArray<TWeakObjectPtr<UMassProcessor>>& InOutRemovedDynamicProcessors
		, EProcessorExecutionFlags InExecutionFlags, const TSharedRef<FMassEntityManager>& EntityManager
		, FMassProcessorDependencySolver::FResult& InOutOptionalResult);

	UMassCompositeProcessor& PhaseProcessor;
	TConstArrayView<TObjectPtr<UMassProcessor>> SeedProcessors;
	UObject& ProcessorOuter;
	bool bInitializeCreatedProcessors = true;
	bool bIsGameRuntime = true;
};

/**
 * Hosts a set of registered processing phases: their processor graphs, per-phase processing queues,
 * start/end events, dynamic-processor membership, and pause semantics. The coordinator owns everything
 * about WHAT a phase executes; WHEN a phase executes belongs to its driver - the coordinator's only
 * execution entry is ExecutePhase, deliberately free of any ticking or world concepts.
 */
struct FPhaseCoordinator : public FGCObject
{
public:
	UE_API FPhaseCoordinator();
	UE_API virtual ~FPhaseCoordinator() override;
	FPhaseCoordinator(const FPhaseCoordinator&) = delete;
	FPhaseCoordinator& operator=(const FPhaseCoordinator&) = delete;
	FPhaseCoordinator(FPhaseCoordinator&&) = delete;
	FPhaseCoordinator& operator=(FPhaseCoordinator&&) = delete;

	/**
	 * Registers all given phases (in order - handles are issued sequentially from 0). Registration creates the
	 * phase slots, which makes handles, FindPhaseByName, and the OnPhaseStart/OnPhaseEnd delegates usable before
	 * Initialize - consumers commonly subscribe to phase events ahead of full configuration. When called again
	 * with the same number of phases the existing slots are updated in place, preserving registered delegates;
	 * changing the number of phases is only supported while no phase carries live state (a created processor
	 * graph host, bound phase-event delegates, or registered/pending dynamic processors) - handles, delegate
	 * registrations, and dynamic-processor bookkeeping are index-bound and would silently dangle otherwise.
	 */
	UE_API void RegisterPhases(TConstArrayView<FPhaseDescriptor> Phases);

	/**
	 * Registers the given phases (see RegisterPhases) and creates their processor graph hosts. Calling it
	 * again overrides the previous configuration, preserving delegates registered with already-known phases;
	 * a same-shape reconfigure is supported even while running (game thread only) - changing the number of
	 * phases is not supported once any phase has live state (see RegisterPhases).
	 */
	UE_API void Initialize(UObject& InOwner, TConstArrayView<FPhaseDescriptor> Phases, EProcessorExecutionFlags InExecutionFlags);

	/**
	 * Tears the phases down, disarming execution and unbinding the entity manager (see ClearEntityManager).
	 * Needs to be called before destruction, ideally before the owner's BeginDestroy (an FGCObject limitation).
	 */
	UE_API void Deinitialize();

	/** @return handle of the phase registered under the given name; invalid handle if not found. O(NumPhases). */
	UE_API FPhaseHandle FindPhaseByName(FName Name) const;

	int32 GetNumPhases() const
	{
		return Phases.Num();
	}

	FPhaseHandle GetPhaseHandle(const int32 PhaseIndex) const
	{
		return Phases.IsValidIndex(PhaseIndex) ? FPhaseHandle(PhaseIndex, CoordinatorSerial) : FPhaseHandle();
	}

	/**
	 * Canonical-phase convenience overload. Only meaningful for phase sets registered index-aligned with
	 * EMassProcessingPhase - which is how the world driver preregisters the canonical phases.
	 */
	FPhaseHandle GetPhaseHandle(const EMassProcessingPhase Phase) const
	{
		return GetPhaseHandle(static_cast<int32>(Phase));
	}

	/**
	 * Binds the entity manager the phases execute against and arms execution. The tick-less equivalent of
	 * the world driver's Start: after this call ExecutePhase performs actual work. Rebinding unbinds the
	 * previous entity manager first; passing null is equivalent to ClearEntityManager.
	 */
	UE_API void SetEntityManager(const TSharedPtr<FMassEntityManager>& InEntityManager);

	/** Unbinds the entity manager and disarms execution. */
	UE_API void ClearEntityManager();

	bool IsRunning() const
	{
		return EntityManager.IsValid();
	}

	const TSharedPtr<FMassEntityManager>& GetEntityManager() const
	{
		return EntityManager;
	}

	UE_API FMassEntityManager& GetEntityManagerRef() const;

	/**
	 * The execution entry: rebuilds the phase's processor graph when needed, broadcasts OnPhaseStart, runs
	 * the graph (through the processing queue, the parallel executor, or single-threaded, per configuration),
	 * and broadcasts OnPhaseEnd once the work completes (asynchronously in the parallel modes, with the
	 * phase's tail chained into InCompletionEvent via DontCompleteUntil). Does nothing until an entity
	 * manager is bound (see SetEntityManager). Phases execute one at a time - concurrent ExecutePhase calls
	 * are not supported (the coordinator's per-phase-start bookkeeping, including draining the pending
	 * dynamic-processor operations, is single-consumer).
	 * @param InCompletionEvent required to be valid - the parallel paths chain the phase's async tail into it.
	 * @param CurrentThread the named thread this call is made on - passed through to task scheduling, so it
	 *	must be accurate; deliberately not defaulted.
	 */
	UE_API void ExecutePhase(FPhaseHandle Phase, float DeltaTime, const FGraphEventRef& InCompletionEvent
		, ENamedThreads::Type CurrentThread);

	/**
	 * Both accessors require Phase to be a valid handle: in builds with check macros compiled out, an invalid handle
	 * returns a shared fallback event that is never broadcast, so delegates bound through it are silently inert.
	 */
	UE_API FOnPhaseEvent& GetOnPhaseStart(FPhaseHandle Phase);
	UE_API FOnPhaseEvent& GetOnPhaseEnd(FPhaseHandle Phase);

	/**
	 * Controls whether the processing-queue path blocks the calling (game) thread to completion during each phase,
	 * with non-pumping waits, so foreign game-thread tasks cannot be serviced mid-phase. Only has an effect while
	 * mass.UseProcessingQueue is true. Defaults to off, which is what game and PIE worlds run with.
	 */
	void SetBlockMainThreadDuringProcessing(const bool bInBlock)
	{
		bBlockMainThreadDuringProcessing = bInBlock;
	}
	bool ShouldBlockMainThreadDuringProcessing() const
	{
		return bBlockMainThreadDuringProcessing;
	}

	/**
	 * Determine if this coordinator is currently paused. While paused, phases still transition (events fire,
	 * dynamic-processor operations get applied) but processor graphs do not execute.
	 */
	bool IsPaused() const
	{
		return bIsPaused;
	}

	/**
	 * Requests a pause. The toggle latches at the cycle-end phase's end when a cycle is declared (letting the
	 * current cycle complete), at the start of the next executed phase otherwise - never mid-phase and never
	 * from this call itself, so IsPaused stays consistent for the whole of any given phase execution.
	 * Note that with a cycle declared the latch only applies when the marked phases actually execute - a
	 * driver that stops executing the cycle-marked phases (while still driving others) never applies pending
	 * toggles; such drivers should register their phase set without cycle markers instead.
	 */
	UE_API void Pause();

	/** Requests an unpause; latches at the cycle-start phase's start, or the next executed phase without a declared cycle. */
	UE_API void Resume();

	/**
	 * Queues the given processor for insertion into the given phase's graph. Pending operations are applied
	 * (including processor initialization) at the start of the next executed phase, whichever phase that is;
	 * the target phase's graph picks the insertion up when that phase next executes. The processor needs to
	 * be fully formed. The target phase is fixed at registration - changing the processor's configured
	 * ProcessingPhase afterwards has no effect on its phase membership.
	 */
	UE_API void RegisterDynamicProcessor(UMassProcessor& Processor, FPhaseHandle Phase);
	/** Queues removal of a previously registered dynamic processor from the given phase's graph. */
	UE_API void UnregisterDynamicProcessor(UMassProcessor& Processor, FPhaseHandle Phase);
	/**
	 * Queues a rebuild of the graph of the phase the processor is registered with, applied when that phase next
	 * executes, to pick up scheduling changes such as its game thread requirement or execution order. The processor
	 * stays in the phase and is not re-initialized.
	 */
	UE_API void RefreshDynamicProcessorScheduling(UMassProcessor& Processor, FPhaseHandle Phase);

	struct FPhaseGraphBuildState
	{
		FMassProcessorDependencySolver::FResult LastResult;
		bool bNewArchetypes = true;
		bool bProcessorsNeedRebuild = true;
		bool bInitialized = false;

		/** Restores the freshly-constructed state, which means a full graph rebuild is due at the next execution. */
		UE_API void Reset();
	};

	UE_API const UMassCompositeProcessor* GetPhaseProcessor(FPhaseHandle Phase) const;

#if WITH_MASSENTITY_DEBUG
	UE_API TConstArrayView<FPhaseGraphBuildState> DebugGetProcessingGraphBuildStates() const;
#endif // WITH_MASSENTITY_DEBUG

protected:
	// FGCObject interface
	UE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	UE_API virtual FString GetReferencerName() const override;
	// End of FGCObject interface

	/** Per-phase execution and configuration state. Heap-held (see Phases) - async completion paths capture its address. */
	struct FPhaseState
	{
		explicit FPhaseState(const FPhaseDescriptor& InDescriptor);

		/** Registration-time configuration; SeedProcessors is mutable state (module unloads prune it). */
		FName Name;
		TArray<TObjectPtr<UMassProcessor>> SeedProcessors;
		bool bIsCycleStart = false;
		bool bIsCycleEnd = false;

		/** Composite processor hosting the phase's graph. GC-referenced via AddReferencedObjects. */
		TObjectPtr<UMassCompositeProcessor> PhaseProcessor = nullptr;

		FProcessingQueue ProcessingQueue;
		FOnPhaseEvent OnPhaseStart;
		FOnPhaseEvent OnPhaseEnd;

		TSharedPtr<FMassObserverManager::FObserverLock> ObserversLockPtr;

		/** Registration-time intent (see FPhaseDescriptor::bRunInParallelMode). */
		bool bAllowParallelMode = true;
		/** Effective mode for the current execution: bAllowParallelMode combined with the global CVar at phase start. */
		bool bRunInParallelMode = true;
	};

	UE_API void OnPhaseStartInternal(FPhaseState& Phase, int32 PhaseIndex);
	UE_API void OnPhaseEndInternal(FPhaseState& Phase, int32 PhaseIndex, float DeltaTime);
	UE_API void OnParallelExecutionDone(FPhaseState& Phase, int32 PhaseIndex, float DeltaTime);
	UE_API void RebuildPhaseGraphIfNeeded(FPhaseState& Phase, int32 PhaseIndex);
	UE_API void ApplyPendingPauseToggle(bool bAtCycleStart, bool bAtCycleEnd);

	UE_API void RegisterDynamicProcessorInternal(TNotNull<UMassProcessor*> Processor, int32 PhaseIndex);
	UE_API void UnregisterDynamicProcessorInternal(TNotNull<UMassProcessor*> Processor, int32 PhaseIndex);
	UE_API void RefreshDynamicProcessorSchedulingInternal(TNotNull<UMassProcessor*> Processor, int32 PhaseIndex);
	UE_API void DrainPendingDynamicProcessorOperations();

	/** Single choke point for dirtying a phase's graph build state from dynamic-processor bookkeeping indices. */
	UE_API void MarkPhaseGraphDirty(int32 PhaseIndex);

	UE_API void OnNewArchetype(const FMassArchetypeHandle& NewArchetype);
	UE_API void OnModulePackagesUnloaded(TConstArrayView<UPackage*> Packages);

	bool IsValidHandle(const FPhaseHandle Phase) const
	{
		return Phases.IsValidIndex(Phase.Index) && Phase.OwnerSerial == CoordinatorSerial;
	}

protected:
	/** TUniquePtr elements so FPhaseState addresses stay stable - async completion lambdas capture them. */
	TArray<TUniquePtr<FPhaseState>> Phases;

	/** Index-aligned with Phases; (re)sized by RegisterPhases together with Phases, so it only ever reallocates on a phase-set shape change. */
	TArray<FPhaseGraphBuildState> GraphBuildStates;

	enum class EDynamicProcessorOperationType : uint8
	{
		Add,
		Remove,
		Refresh
	};
	struct FDynamicProcessorOperation
	{
		FDynamicProcessorOperation() = default;
		FDynamicProcessorOperation(UMassProcessor& InProcessor, const int32 InPhaseIndex, const EDynamicProcessorOperationType InType)
			: Processor(&InProcessor), PhaseIndex(InPhaseIndex), Type(InType)
		{
		}

		/** TStrongObjectPtr so GC cannot collect the processor instance while its operation waits in the queue. */
		TStrongObjectPtr<UMassProcessor> Processor;
		int32 PhaseIndex = INDEX_NONE;
		EDynamicProcessorOperationType Type = EDynamicProcessorOperationType::Add;
	};
	/**
	 * All pending dynamic-processor operations, in submission order. Deliberately a single queue rather than
	 * one per phase: an add and a subsequent remove of the same processor always get applied in that order,
	 * even when the two operations target different phases.
	 */
	TMpscQueue<FDynamicProcessorOperation> PendingDynamicProcessors;

	/** All dynamic processors across phases, with index-aligned target phase indices (kept as two arrays for GC's AddStableReferenceArray). */
	TArray<TObjectPtr<UMassProcessor>> DynamicProcessors;
	TArray<int32> DynamicProcessorPhaseIndices;
	TArray<TWeakObjectPtr<UMassProcessor>> RemovedDynamicProcessors;

	TSharedPtr<FMassEntityManager> EntityManager;

	/** Index of the currently executing phase; INDEX_NONE outside phase execution. Phases execute one at a time. */
	int32 CurrentPhaseIndex = INDEX_NONE;

	TWeakObjectPtr<UObject> Owner;

	/**
	 * Uniquely identifies this coordinator's current phase registration; stamped on issued FPhaseHandles
	 * (see IsValidHandle). Regenerated whenever RegisterPhases changes the phase set's shape, invalidating
	 * all previously issued handles.
	 */
	uint32 CoordinatorSerial;

	FDelegateHandle OnNewArchetypeHandle;
	FDelegateHandle ModulesUnloadedHandle;

	EProcessorExecutionFlags ProcessorExecutionFlags = EProcessorExecutionFlags::None;
	bool bIsAllowedToExecute = false;

	bool bBlockMainThreadDuringProcessing = false;

	bool bIsPaused = false;
	bool bIsPauseTogglePending = false;
	bool bAnyCycleMarkers = false;
};

} // namespace UE::Mass

#undef UE_API
