// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/PhaseCoordinator.h"
#include "Mass/Debugger.h"
#include "Mass/DebugLogging.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityTrace.h"
#include "Mass/Executor.h"
#include "Mass/CommandBuffer.h"
#include "Mass/ProcessingContext.h"
#include "MassLogging.h"
#include "Misc/StringOutputDevice.h"
#include "HAL/IConsoleManager.h"
#include "UObject/Package.h"

#include <atomic>

DECLARE_CYCLE_STAT(TEXT("Mass Phase Execute"), STAT_Mass_PhaseExecute, STATGROUP_Mass);
DECLARE_CYCLE_STAT(TEXT("Mass Phase Configure Pipeline Creation"), STAT_Mass_PhaseConfigurePipelineCreation, STATGROUP_Mass);

namespace UE::Mass::Tweakables
{
	bool bFullyParallel = MASS_DO_PARALLEL;
	bool bUseProcessingQueue = true;
	bool bIncrementalGraphInvalidation = false;

	namespace
	{
	FAutoConsoleVariableRef CVars[] = {
		{TEXT("mass.FullyParallel"), bFullyParallel, TEXT("Enables mass processing distribution to all available thread (via the task graph)")},
		{TEXT("mass.UseProcessingQueue"), bUseProcessingQueue, TEXT("Enable MassProcessingQueue for executing processing phases.")},
		{TEXT("mass.IncrementalGraphInvalidation"), bIncrementalGraphInvalidation,
			TEXT("When enabled, new archetypes trigger processing graph rebuilds only when they can affect the graph's shape ")
			TEXT("(a pruned processor getting revived, or an archetype overlap appearing between processors with conflicting ")
			TEXT("element access). When disabled, any new archetype invalidates the graphs.")},
	};
	} // anonymous namespace
} // namespace UE::Mass::Tweakables

namespace UE::Mass
{

//----------------------------------------------------------------------//
// FPhaseProcessorConfigurationHelper
//----------------------------------------------------------------------//
void FPhaseProcessorConfigurationHelper::Configure(TArrayView<UMassProcessor* const> DynamicProcessors
	, TArray<TWeakObjectPtr<UMassProcessor>>& InOutRemovedDynamicProcessors
	, EProcessorExecutionFlags InExecutionFlags, const TSharedRef<FMassEntityManager>& EntityManager
	, FMassProcessorDependencySolver::FResult& InOutOptionalResult)
{
	FMassRuntimePipeline TmpPipeline(PhaseProcessor.GetChildProcessorsView(), InExecutionFlags);
	{
		SCOPE_CYCLE_COUNTER(STAT_Mass_PhaseConfigurePipelineCreation);

		// reusing the processor instances pruned during previous graph builds - keeping the instances alive
		// lets their queries retain cached archetype data, so the queries only need to process archetypes
		// added since the last time the given query updated. Note this also means a processor instance survives
		// prune/revive cycles with its state intact rather than getting recreated from its CDO - consistent
		// with UpdateProcessorsCollection reusing the active processor instances. ResolveDependencies call
		// below will repopulate InOutOptionalResult with this build's results, including the new pruned
		// processors list.
		TmpPipeline.AppendProcessors(InOutOptionalResult.PrunedProcessors);
		InOutOptionalResult.Reset();

		if (TmpPipeline.Num())
		{
			// some previously added dynamic processors were either in the active processor group,
			// or were among the pruned processors. At this point we have both groups in TmpPipeline now
			// so we need to check if any of these processors have been removed since las processing
			// graph recreation
			for (int32 Index = InOutRemovedDynamicProcessors.Num() - 1; Index >= 0; --Index)
			{
				if (const UMassProcessor* RemovedProcessor = InOutRemovedDynamicProcessors[Index].Get())
				{
					if (TmpPipeline.RemoveProcessor(*RemovedProcessor) == false)
					{
						continue;
					}
				}
				InOutRemovedDynamicProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
			}
		}

		for (UMassProcessor* Processor : DynamicProcessors)
		{
			checkf(Processor != nullptr, TEXT("Dynamic processor provided to MASS is null."));
			TmpPipeline.AppendUniqueProcessor(*Processor);
		}

		UObject* Owner = EntityManager->GetOwner();
		check(Owner);
		// @todo consider doing this only during initial config.
		TmpPipeline.AppendUniqueRuntimeProcessorCopies(SeedProcessors, *Owner, EntityManager);
	}

	TArray<FMassProcessorOrderInfo> SortedProcessors;
	FMassProcessorDependencySolver Solver(TmpPipeline.GetMutableProcessors(), bIsGameRuntime);

	Solver.ResolveDependencies(SortedProcessors, EntityManager, &InOutOptionalResult);

	PhaseProcessor.UpdateProcessorsCollection(SortedProcessors, InExecutionFlags);

#if WITH_MASSENTITY_DEBUG
	for (const FMassProcessorOrderInfo& ProcessorOrderInfo : SortedProcessors)
	{
		TmpPipeline.RemoveProcessor(*ProcessorOrderInfo.Processor);
	}

	if (TmpPipeline.Num())
	{
		UE_MASS_DEBUG_LOGF(&PhaseProcessor, LogMass, Verbose, "Discarding processors due to not having anything to do (no relevant Archetypes):");
		for (UMassProcessor* Processor : TmpPipeline.GetProcessors())
		{
			UE_MASS_DEBUG_LOGF(&PhaseProcessor, LogMass, Verbose, "\t%ls", *Processor->GetProcessorName());
		}
	}
#endif // WITH_MASSENTITY_DEBUG

	if (Solver.IsSolvingForSingleThread() == false)
	{
		PhaseProcessor.BuildFlatProcessingGraph(SortedProcessors);
	}

	if (bInitializeCreatedProcessors)
	{
		PhaseProcessor.InitializeInternal(ProcessorOuter, EntityManager);
	}
}

//----------------------------------------------------------------------//
// FPhaseCoordinator::FPhaseGraphBuildState
//----------------------------------------------------------------------//
void FPhaseCoordinator::FPhaseGraphBuildState::Reset()
{
	LastResult.Reset();
	bNewArchetypes = true;
	bProcessorsNeedRebuild = true;
	bInitialized = false;
}

//----------------------------------------------------------------------//
// FPhaseCoordinator::FPhaseState
//----------------------------------------------------------------------//
FPhaseCoordinator::FPhaseState::FPhaseState(const FPhaseDescriptor& InDescriptor)
	: Name(InDescriptor.Name)
	, SeedProcessors(InDescriptor.SeedProcessors)
	, bIsCycleStart(InDescriptor.bIsCycleStart)
	, bIsCycleEnd(InDescriptor.bIsCycleEnd)
	, bAllowParallelMode(InDescriptor.bRunInParallelMode)
	, bRunInParallelMode(InDescriptor.bRunInParallelMode)
{
}

//----------------------------------------------------------------------//
// FPhaseCoordinator
//----------------------------------------------------------------------//
namespace Private
{
	uint32 MakeCoordinatorSerial()
	{
		static std::atomic<uint32> NextCoordinatorSerial{ 1 };
		return NextCoordinatorSerial.fetch_add(1, std::memory_order_relaxed);
	}
} // namespace Private

FPhaseCoordinator::FPhaseCoordinator()
	: CoordinatorSerial(Private::MakeCoordinatorSerial())
{
}

FPhaseCoordinator::~FPhaseCoordinator()
{
	// Mirrors Deinitialize's cleanup: a coordinator destroyed without a Deinitialize call must not leave a raw
	// `this` registered on the entity manager's new-archetype event or on a global delegate - the next
	// broadcast of either would call into freed memory.
	ClearEntityManager();

	if (ModulesUnloadedHandle.IsValid())
	{
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(ModulesUnloadedHandle);
		ModulesUnloadedHandle.Reset();
	}
}

void FPhaseCoordinator::RegisterPhases(TConstArrayView<FPhaseDescriptor> InPhases)
{
	// the same-shape branch below updates FPhaseState slots in place (name, seed processors, cycle markers),
	// state an in-flight phase execution reads - including the phase name the trace region is keyed on
	ensureMsgf(CurrentPhaseIndex == INDEX_NONE, TEXT("%hs called while phase %d is still executing"), __FUNCTION__, CurrentPhaseIndex);

	if (Phases.Num() != InPhases.Num())
	{
		// changing the phase set's shape is only supported while no phase carries live state - registered
		// delegates, issued handles, and dynamic-processor bookkeeping are index-bound and would silently
		// dangle otherwise, and in-flight completion lambdas capture FPhaseState addresses that Reset would free
		const bool bAnyLiveState = Phases.ContainsByPredicate(
			[](const TUniquePtr<FPhaseState>& PhaseState)
			{
				return PhaseState->PhaseProcessor != nullptr
					|| PhaseState->OnPhaseStart.IsBound() || PhaseState->OnPhaseEnd.IsBound();
			})
			|| DynamicProcessors.IsEmpty() == false
			|| PendingDynamicProcessors.IsEmpty() == false;
		checkf(bAnyLiveState == false
			, TEXT("%hs: changing the number of registered phases (%d -> %d) is not supported ")
			TEXT("once any phase has a processor graph, bound delegates, or dynamic processors")
			, __FUNCTION__, Phases.Num(), InPhases.Num());

		// the new phase set invalidates all previously issued handles - their indices could silently land in
		// the new range, addressing a different phase
		CoordinatorSerial = Private::MakeCoordinatorSerial();

		Phases.Reset(InPhases.Num());
		GraphBuildStates.Reset(InPhases.Num());
		GraphBuildStates.AddDefaulted(InPhases.Num());

		for (const FPhaseDescriptor& Descriptor : InPhases)
		{
			Phases.Add(MakeUnique<FPhaseState>(Descriptor));
		}
	}
	else
	{
		// same shape: update the existing slots in place, preserving registered OnPhaseStart/OnPhaseEnd
		// delegates and pending dynamic-processor operations
		for (int32 PhaseIndex = 0; PhaseIndex < InPhases.Num(); ++PhaseIndex)
		{
			const FPhaseDescriptor& Descriptor = InPhases[PhaseIndex];
			FPhaseState& PhaseState = *Phases[PhaseIndex];
			PhaseState.Name = Descriptor.Name;
			PhaseState.SeedProcessors = Descriptor.SeedProcessors;
			PhaseState.bIsCycleStart = Descriptor.bIsCycleStart;
			PhaseState.bIsCycleEnd = Descriptor.bIsCycleEnd;
			PhaseState.bAllowParallelMode = Descriptor.bRunInParallelMode;
			PhaseState.bRunInParallelMode = Descriptor.bRunInParallelMode;
			GraphBuildStates[PhaseIndex].Reset();
		}
	}

	int32 CycleStartCount = 0;
	int32 CycleEndCount = 0;
	for (const FPhaseDescriptor& Descriptor : InPhases)
	{
		CycleStartCount += Descriptor.bIsCycleStart ? 1 : 0;
		CycleEndCount += Descriptor.bIsCycleEnd ? 1 : 0;
	}
	ensureMsgf(CycleStartCount <= 1 && CycleEndCount <= 1 && (CycleStartCount > 0) == (CycleEndCount > 0)
		, TEXT("Cycle markers only work as a pair, with at most one phase carrying each (got %d starts / %d ends)")
		, CycleStartCount, CycleEndCount);
	// a lopsided marker set would wedge one of the pause-toggle directions (nothing to latch it), so only a
	// complete pair disables the every-phase-boundary fallback
	bAnyCycleMarkers = (CycleStartCount > 0) && (CycleEndCount > 0);
}

void FPhaseCoordinator::Initialize(UObject& InOwner, TConstArrayView<FPhaseDescriptor> InPhases
	, const EProcessorExecutionFlags InExecutionFlags)
{
	// note: a same-shape Initialize while running is a supported, game-thread-only operation (editor settings
	// changes reconfigure live phase managers this way); RegisterPhases guards the phase-count-changing case.
	// It is only supported BETWEEN phase executions though - the loop below replaces the phase processors, and
	// an async tail still executing the old composite would lose its only GC root.
	ensureMsgf(CurrentPhaseIndex == INDEX_NONE, TEXT("%hs called while phase %d is still executing"), __FUNCTION__, CurrentPhaseIndex);

	Owner = &InOwner;
	ProcessorExecutionFlags = InExecutionFlags;

	RegisterPhases(InPhases);

	for (int32 PhaseIndex = 0; PhaseIndex < InPhases.Num(); ++PhaseIndex)
	{
		const FPhaseDescriptor& Descriptor = InPhases[PhaseIndex];
		FPhaseState& PhaseState = *Phases[PhaseIndex];

		UClass* GroupClass = Descriptor.GroupClass.Get();
		UMassCompositeProcessor* PhaseProcessor = NewObject<UMassCompositeProcessor>(&InOwner
			, GroupClass ? GroupClass : UMassCompositeProcessor::StaticClass()
			, *FString::Printf(TEXT("ProcessingPhase_%s"), *PhaseState.Name.ToString()));
		check(PhaseProcessor);
		PhaseState.PhaseProcessor = PhaseProcessor;

		UE_MASS_DEBUG_REDIRECT(PhaseProcessor, &InOwner);
		if (Descriptor.WellKnownPhase != EMassProcessingPhase::MAX)
		{
			PhaseProcessor->SetProcessingPhase(Descriptor.WellKnownPhase);
		}
		PhaseProcessor->SetGroupName(FName(FString::Printf(TEXT("%s Group"), *PhaseState.Name.ToString())));

#if WITH_MASSENTITY_DEBUG
		FStringOutputDevice Ar;
		PhaseProcessor->DebugOutputDescription(Ar);
		UE_MASS_DEBUG_LOGF(&InOwner, LogMass, Verbose, "Setting new group processor for phase %ls:\n%ls", *PhaseState.Name.ToString(), *Ar);
#endif // WITH_MASSENTITY_DEBUG
	}

	if (!ModulesUnloadedHandle.IsValid())
	{
		ModulesUnloadedHandle = FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.AddRaw(this, &FPhaseCoordinator::OnModulePackagesUnloaded);
	}

	UE_LOGF(LogMass, Log, "FPhaseCoordinator::Initialize complete. bUseProcessingQueue=%ls"
		, UE::Mass::Tweakables::bUseProcessingQueue ? TEXT("true") : TEXT("false"));
}

void FPhaseCoordinator::Deinitialize()
{
	// deinitializing mid-phase would clear state in-flight completion lambdas still use - and it is what the
	// shape-change guard in RegisterPhases relies on to equate "live state" with "potentially in flight"
	ensureMsgf(CurrentPhaseIndex == INDEX_NONE, TEXT("%hs called while phase %d is still executing"), __FUNCTION__, CurrentPhaseIndex);

	// disarm execution and unbind from the entity manager first - the phase processors are going away, so a
	// late ExecutePhase call must turn into a no-op rather than reach a null processor
	ClearEntityManager();

	for (const TUniquePtr<FPhaseState>& PhaseState : Phases)
	{
		PhaseState->PhaseProcessor = nullptr;
	}

	for (FPhaseGraphBuildState& GraphBuildState : GraphBuildStates)
	{
		GraphBuildState.Reset();
	}

	DynamicProcessors.Reset();
	DynamicProcessorPhaseIndices.Reset();
	RemovedDynamicProcessors.Reset();

	// manually deque the pending operations, since there's no guarantee that this
	// FPhaseCoordinator instance is getting destroyed right after this call
	FDynamicProcessorOperation DummyElement;
	while (PendingDynamicProcessors.Dequeue(DummyElement))
	{
		// empty on purpose
	}

	if (ModulesUnloadedHandle.IsValid())
	{
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(ModulesUnloadedHandle);
		ModulesUnloadedHandle.Reset();
	}
}

FPhaseHandle FPhaseCoordinator::FindPhaseByName(const FName Name) const
{
	for (int32 PhaseIndex = 0; PhaseIndex < Phases.Num(); ++PhaseIndex)
	{
		if (Phases[PhaseIndex]->Name == Name)
		{
			return FPhaseHandle(PhaseIndex, CoordinatorSerial);
		}
	}
	return FPhaseHandle();
}

void FPhaseCoordinator::SetEntityManager(const TSharedPtr<FMassEntityManager>& InEntityManager)
{
	if (EntityManager)
	{
		EntityManager->GetOnNewArchetypeEvent().Remove(OnNewArchetypeHandle);
		OnNewArchetypeHandle.Reset();
	}

	EntityManager = InEntityManager;

	if (EntityManager)
	{
		OnNewArchetypeHandle = EntityManager->GetOnNewArchetypeEvent().AddRaw(this, &FPhaseCoordinator::OnNewArchetype);
	}
	bIsAllowedToExecute = EntityManager.IsValid();
}

void FPhaseCoordinator::ClearEntityManager()
{
	SetEntityManager(nullptr);
}

FMassEntityManager& FPhaseCoordinator::GetEntityManagerRef() const
{
	check(EntityManager);
	return *EntityManager.Get();
}

namespace Private
{
	/**
	 * Returned to invalid-handle delegate queries when check macros are compiled out. A single process-wide
	 * sink shared by all coordinators; no coordinator ever broadcasts it.
	 */
	FOnPhaseEvent& GetInvalidHandleFallbackEvent()
	{
		static FOnPhaseEvent FallbackEvent;
		return FallbackEvent;
	}
} // namespace Private

FOnPhaseEvent& FPhaseCoordinator::GetOnPhaseStart(const FPhaseHandle Phase)
{
	checkf(IsValidHandle(Phase), TEXT("%hs called with an invalid phase handle"), __FUNCTION__);
	return IsValidHandle(Phase) ? Phases[Phase.GetIndex()]->OnPhaseStart : Private::GetInvalidHandleFallbackEvent();
}

FOnPhaseEvent& FPhaseCoordinator::GetOnPhaseEnd(const FPhaseHandle Phase)
{
	checkf(IsValidHandle(Phase), TEXT("%hs called with an invalid phase handle"), __FUNCTION__);
	return IsValidHandle(Phase) ? Phases[Phase.GetIndex()]->OnPhaseEnd : Private::GetInvalidHandleFallbackEvent();
}

const UMassCompositeProcessor* FPhaseCoordinator::GetPhaseProcessor(const FPhaseHandle Phase) const
{
	return IsValidHandle(Phase) ? Phases[Phase.GetIndex()]->PhaseProcessor.Get() : nullptr;
}

void FPhaseCoordinator::ExecutePhase(const FPhaseHandle Phase, const float DeltaTime, const FGraphEventRef& InCompletionEvent
	, const ENamedThreads::Type CurrentThread)
{
	// contract checks sit above the disarmed early-return on purpose - a driver violating them should find out
	// deterministically, not only once the coordinator gets armed
	checkf(IsValidHandle(Phase), TEXT("%hs called with an invalid phase handle"), __FUNCTION__);
	checkf(InCompletionEvent.IsValid()
		, TEXT("%hs requires a valid completion event - the parallel paths chain the phase's async tail into it"), __FUNCTION__);

	// with check macros compiled out the contract violations above still need a defined outcome - bail
	// rather than index the phase array with an invalid handle
	if (IsValidHandle(Phase) == false || InCompletionEvent.IsValid() == false)
	{
		return;
	}

	if (bIsAllowedToExecute == false)
	{
		return;
	}

	SCOPE_CYCLE_COUNTER(STAT_Mass_PhaseExecute);
	SCOPE_CYCLE_COUNTER(STAT_Mass_Total);

	const int32 PhaseIndex = Phase.GetIndex();
	FPhaseState& PhaseState = *Phases[PhaseIndex];

	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("FPhaseCoordinator::ExecutePhase %s"), *PhaseState.Name.ToString()));

	// Phase sets that declare no cycle latch pending pause toggles at the next phase boundary - never
	// mid-phase, so IsPaused stays consistent for the whole of any given phase execution.
	if (bAnyCycleMarkers == false)
	{
		ApplyPendingPauseToggle(/*bAtCycleStart=*/true, /*bAtCycleEnd=*/true);
	}

	OnPhaseStartInternal(PhaseState, PhaseIndex);
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/PhaseStartDelegate"));
		PhaseState.OnPhaseStart.Broadcast(DeltaTime);
	}

	check(PhaseState.PhaseProcessor);

	FMassEntityManager& EntityManagerRef = GetEntityManagerRef();

	if (PhaseState.bRunInParallelMode && UE::Mass::Tweakables::bUseProcessingQueue && IsPaused() == false)
	{
		PhaseState.ObserversLockPtr = EntityManagerRef.GetOrMakeObserversLock().ToSharedPtr();
		bool bWorkRequested = false;
		if (PhaseState.PhaseProcessor->IsEmpty() == false)
		{
			FMassProcessingContext Context(EntityManagerRef, DeltaTime);
			auto OnProcessingDone = [this, &PhaseState, PhaseIndex, DeltaTime]()
				{
					OnParallelExecutionDone(PhaseState, PhaseIndex, DeltaTime);
				};
			auto OnPreCommandFlush = [&PhaseState]()
				{
					PhaseState.ObserversLockPtr = nullptr;
				};
			const FGraphEventRef CleanupEvent = PhaseState.ProcessingQueue.Execute_GetEventRef(MoveTemp(Context)
				, CurrentThread, bBlockMainThreadDuringProcessing ? EBlockMainThread::Yes : EBlockMainThread::No
				, OnProcessingDone, OnPreCommandFlush);
			if (CleanupEvent.IsValid())
			{
				InCompletionEvent->DontCompleteUntil(CleanupEvent);
				bWorkRequested = true;
			}
		}
		if (bWorkRequested == false)
		{
			PhaseState.ObserversLockPtr = nullptr;
			OnParallelExecutionDone(PhaseState, PhaseIndex, DeltaTime);
		}
	}
	else if (PhaseState.bRunInParallelMode && IsPaused() == false)
	{
		bool bWorkRequested = false;
		if (PhaseState.PhaseProcessor->IsEmpty() == false)
		{
			PhaseState.ObserversLockPtr = EntityManagerRef.GetOrMakeObserversLock().ToSharedPtr();
			FMassProcessingContext Context(EntityManagerRef, DeltaTime);

			auto OnProcessingDone = [this, &PhaseState, PhaseIndex, DeltaTime]()
				{
					OnParallelExecutionDone(PhaseState, PhaseIndex, DeltaTime);
				};

			auto OnPreCommandFlush = [&PhaseState]()
				{
					PhaseState.ObserversLockPtr = nullptr;
				};

			const FGraphEventRef PipelineCompletionEvent = UE::Mass::Executor::TriggerParallelTasks(*PhaseState.PhaseProcessor, MoveTemp(Context),
				OnProcessingDone, CurrentThread, OnPreCommandFlush);
			if (PipelineCompletionEvent.IsValid())
			{
				InCompletionEvent->DontCompleteUntil(PipelineCompletionEvent);
				bWorkRequested = true;
			}
		}
		if (bWorkRequested == false)
		{
			PhaseState.ObserversLockPtr = nullptr;
			OnParallelExecutionDone(PhaseState, PhaseIndex, DeltaTime);
		}
	}
	else
	{
		if (IsPaused() == false)
		{
			PhaseState.ObserversLockPtr = EntityManagerRef.GetOrMakeObserversLock().ToSharedPtr();
			// note that it's important to create the processing context in this scope
			// so that it wraps up its destruction before we call OnPhaseEnd, which in turn will cause
			// the main EntityManager's command buffer to flush
			FMassProcessingContext Context(EntityManagerRef, DeltaTime);
			UE::Mass::Executor::Run(*PhaseState.PhaseProcessor, Context);

			// release the observer lock before the FMassProcessingContext is destroyed and commands are flushed
			PhaseState.ObserversLockPtr = nullptr;
		}

		{
			LLM_SCOPE_BYNAME(TEXT("Mass/PhaseEndDelegate"));
			PhaseState.OnPhaseEnd.Broadcast(DeltaTime);
		}
		OnPhaseEndInternal(PhaseState, PhaseIndex, DeltaTime);
	}
}

void FPhaseCoordinator::OnParallelExecutionDone(FPhaseState& Phase, const int32 PhaseIndex, const float DeltaTime)
{
	Phase.ObserversLockPtr = nullptr;
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/PhaseEndDelegate"));
		Phase.OnPhaseEnd.Broadcast(DeltaTime);
	}
	OnPhaseEndInternal(Phase, PhaseIndex, DeltaTime);
}

void FPhaseCoordinator::ApplyPendingPauseToggle(const bool bAtCycleStart, const bool bAtCycleEnd)
{
	if (bIsPauseTogglePending == false)
	{
		return;
	}

	if (bIsPaused && bAtCycleStart)
	{
		bIsPaused = false;
		bIsPauseTogglePending = false;
		UE_MASS_DEBUG_LOGF(Owner.Get(), LogMass, Log, "Phase Processing is now Resumed");
	}
	else if (bIsPaused == false && bAtCycleEnd)
	{
		bIsPaused = true;
		bIsPauseTogglePending = false;
		UE_MASS_DEBUG_LOGF(Owner.Get(), LogMass, Log, "Phase Processing is now Paused");
	}
}

void FPhaseCoordinator::OnPhaseStartInternal(FPhaseState& Phase, const int32 PhaseIndex)
{
	ensure(CurrentPhaseIndex == INDEX_NONE);
	CurrentPhaseIndex = PhaseIndex;

	// The VERY FIRST thing we do at the cycle-start phase is to change the Pause state if needed.
	// This way any code that depends on knowing the pause state (if any) gets consistent results.
	if (Phase.bIsCycleStart)
	{
		ApplyPendingPauseToggle(/*bAtCycleStart=*/true, /*bAtCycleEnd=*/false);
	}

	// switch between parallel and single-thread versions only after a given batch of processing has been wrapped
	// up; the global CVar can only downgrade a phase registered as parallel, never override a single-threaded one
	Phase.bRunInParallelMode = Phase.bAllowParallelMode && UE::Mass::Tweakables::bFullyParallel;

	if (PendingDynamicProcessors.IsEmpty() == false)
	{
		DrainPendingDynamicProcessorOperations();
	}

	// trace by the phase's registered name - phase indices are not EMassProcessingPhase values once
	// custom phases enter the picture
	UE_TRACE_MASS_PHASE_BEGIN_NAMED(Phase.Name)

	RebuildPhaseGraphIfNeeded(Phase, PhaseIndex);
}

void FPhaseCoordinator::RebuildPhaseGraphIfNeeded(FPhaseState& Phase, const int32 PhaseIndex)
{
	FPhaseGraphBuildState& GraphBuildState = GraphBuildStates[PhaseIndex];

	if (Owner.IsValid() == false
		|| (GraphBuildState.bNewArchetypes == false && GraphBuildState.bProcessorsNeedRebuild == false))
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE_STR("Mass Rebuild Phase Graph");

	UMassCompositeProcessor* PhaseProcessor = Phase.PhaseProcessor;
	check(PhaseProcessor);
	// phase callbacks only run while an entity manager is bound, which bounds its lifetime here - and
	// every rebuild path below dereferences it unconditionally (Configure via ToSharedRef), as does phase
	// execution itself. Enforcing the invariant up front keeps the CVar paths below behaviorally identical.
	check(EntityManager.IsValid());

	bool bResultUpToDate = false;
	if (GraphBuildState.bInitialized && GraphBuildState.bProcessorsNeedRebuild == false)
	{
		if (UE::Mass::Tweakables::bIncrementalGraphInvalidation)
		{
			// a dedicated scope so that captures can tell a check that concluded "still valid" from an actual
			// re-solve (both otherwise land under this function's outer scope)
			TRACE_CPUPROFILER_EVENT_SCOPE_STR("Mass IncrementalGraphCheck");
			bResultUpToDate = FMassProcessorDependencySolver::IsResultUpToDateIncremental(GraphBuildState.LastResult
				, PhaseProcessor->GetChildProcessorsView(), EntityManager.ToSharedRef());
		}
		else
		{
			bResultUpToDate = FMassProcessorDependencySolver::IsResultUpToDate(GraphBuildState.LastResult, EntityManager);
		}
	}

	if (bResultUpToDate == false)
	{
		// only this phase's dynamic processors take part in its graph
		TArray<UMassProcessor*> PhaseDynamicProcessors;
		for (int32 Index = 0; Index < DynamicProcessors.Num(); ++Index)
		{
			if (DynamicProcessorPhaseIndices[Index] == PhaseIndex)
			{
				PhaseDynamicProcessors.Add(DynamicProcessors[Index]);
			}
		}

		FPhaseProcessorConfigurationHelper Configurator(*PhaseProcessor, Phase.SeedProcessors, *Owner.Get());
		Configurator.Configure(PhaseDynamicProcessors, RemovedDynamicProcessors, ProcessorExecutionFlags
			, EntityManager.ToSharedRef(), GraphBuildState.LastResult);

		GraphBuildState.bInitialized = true;

		if (UE::Mass::Tweakables::bUseProcessingQueue)
		{
			TConstArrayView<UMassProcessor*> Processors = PhaseProcessor->GetChildProcessorsView();
			Phase.ProcessingQueue.SetProcessors(Processors);
		}

#if WITH_MASSENTITY_DEBUG
		UObject* OwnerPtr = Owner.Get();
		// print it all out to vislog
		UE_MASS_DEBUG_LOGF(OwnerPtr, LogMass, Verbose, "Phases initialization done. Current composition:");

		FStringOutputDevice OutDescription;
		PhaseProcessor->DebugOutputDescription(OutDescription);
		UE_MASS_DEBUG_LOGF(OwnerPtr, LogMass, Verbose, "--- %ls", *OutDescription);
		OutDescription.Reset();
#endif // WITH_MASSENTITY_DEBUG
	}

	GraphBuildState.bProcessorsNeedRebuild = false;
	GraphBuildState.bNewArchetypes = false;
}

void FPhaseCoordinator::OnPhaseEndInternal(FPhaseState& Phase, const int32 PhaseIndex, const float DeltaTime)
{
	ensure(CurrentPhaseIndex == PhaseIndex);
	UE_TRACE_MASS_PHASE_END_NAMED(Phase.Name)
	CurrentPhaseIndex = INDEX_NONE;

	// The VERY LAST thing we do at the cycle-end phase is change the Pause state if needed.
	// This way any code that depends on knowing the pause state (if any) gets consistent results.
	if (Phase.bIsCycleEnd)
	{
		ApplyPendingPauseToggle(/*bAtCycleStart=*/false, /*bAtCycleEnd=*/true);
	}

	if (GetEntityManagerRef().Defer().HasPendingCommands())
	{
		GetEntityManagerRef().FlushCommands();
	}
}

void FPhaseCoordinator::Pause()
{
	check(IsInGameThread());
	if (bIsPaused == false)
	{
		bIsPauseTogglePending = true;
	}
	else
	{
		bIsPauseTogglePending = false;
	}
}

void FPhaseCoordinator::Resume()
{
	check(IsInGameThread());
	if (bIsPaused)
	{
		bIsPauseTogglePending = true;
	}
	else
	{
		bIsPauseTogglePending = false;
	}
}

void FPhaseCoordinator::AddReferencedObjects(FReferenceCollector& Collector)
{
	// When adding new members holding object lifetimes, make sure to also keep OnModulePackagesUnloaded in sync!

	auto NullProcessorRemover = [](const TObjectPtr<UMassProcessor>& Processor)
	{
		return !Processor;
	};

	for (const TUniquePtr<FPhaseState>& PhaseState : Phases)
	{
		if (PhaseState->PhaseProcessor)
		{
			Collector.AddReferencedObject(PhaseState->PhaseProcessor);
		}
		verify(PhaseState->SeedProcessors.RemoveAllSwap(NullProcessorRemover) == 0);
		Collector.AddStableReferenceArray(&PhaseState->SeedProcessors);
	}

	// the null scrub needs to run in all configurations - a null slipping through to AddStableReferenceArray
	// is not acceptable in any build flavor. Scrubbed in lockstep with the phase-index array to keep them aligned.
	for (int32 Index = DynamicProcessors.Num() - 1; Index >= 0; --Index)
	{
		if (!ensureMsgf(DynamicProcessors[Index], TEXT("Null dynamic processor found during reference collection")))
		{
			DynamicProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
			DynamicProcessorPhaseIndices.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		}
	}
	Collector.AddStableReferenceArray(&DynamicProcessors);

	// we also need to store our pruned processors
	for (FPhaseGraphBuildState& GraphBuildState : GraphBuildStates)
	{
		verify(GraphBuildState.LastResult.PrunedProcessors.RemoveAllSwap(NullProcessorRemover) == 0);
		Collector.AddStableReferenceArray(&GraphBuildState.LastResult.PrunedProcessors);
	}
}

FString FPhaseCoordinator::GetReferencerName() const
{
	return FString::Printf(TEXT("FPhaseCoordinator(%s)"), *GetNameSafe(Owner.Get()));
}

void FPhaseCoordinator::RegisterDynamicProcessor(UMassProcessor& Processor, const FPhaseHandle Phase)
{
	// TODO: registration used to be threadable and should be made that way again.
	check(IsInGameThread());

	if (ensureMsgf(IsValidHandle(Phase)
		, TEXT("%hs called with an invalid phase handle for processor %s"), __FUNCTION__, *Processor.GetName()))
	{
		PendingDynamicProcessors.Enqueue(Processor, Phase.GetIndex(), EDynamicProcessorOperationType::Add);
	}
}

void FPhaseCoordinator::RegisterDynamicProcessorInternal(TNotNull<UMassProcessor*> Processor, const int32 PhaseIndex)
{
	// TODO: registration used to be threadable and should be made that way again.
	check(IsInGameThread());

	if (Processor->IsInitialized() == false)
	{
		check(EntityManager->GetOwner());
		Processor->CallInitialize(EntityManager->GetOwner(), EntityManager.ToSharedRef());
	}
	DynamicProcessors.Add(Processor);
	DynamicProcessorPhaseIndices.Add(PhaseIndex);
	Processor->MarkAsDynamic();
	MarkPhaseGraphDirty(PhaseIndex);
}

void FPhaseCoordinator::UnregisterDynamicProcessor(UMassProcessor& Processor, const FPhaseHandle Phase)
{
	// TODO: unregistration used to be threadable and should be made that way again.
	check(IsInGameThread());

	if (ensureMsgf(IsValidHandle(Phase)
		, TEXT("%hs called with an invalid phase handle for processor %s"), __FUNCTION__, *Processor.GetName()))
	{
		PendingDynamicProcessors.Enqueue(Processor, Phase.GetIndex(), EDynamicProcessorOperationType::Remove);
	}
}

void FPhaseCoordinator::UnregisterDynamicProcessorInternal(TNotNull<UMassProcessor*> Processor, const int32 PhaseIndex)
{
	// TODO: unregistration used to be threadable and should be made that way again.
	check(IsInGameThread());

	int32 Index = INDEX_NONE;
	if (DynamicProcessors.Find(Processor, Index))
	{
		// dirty the phase the processor was actually registered with - the caller-supplied index may diverge
		// from it (e.g. the processor's configured phase changed after registration)
		const int32 RegisteredPhaseIndex = DynamicProcessorPhaseIndices[Index];
		DynamicProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		DynamicProcessorPhaseIndices.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		MarkPhaseGraphDirty(RegisteredPhaseIndex);

		// it's possible that the given dynamic processor is a part of processing graph at the moment
		// we need to store the information about its removal and use it when rebuilding the graph next time around.
		RemovedDynamicProcessors.Add(Processor);
	}
	else
	{
		checkf(false, TEXT("Unable to remove Processor '%s', as it was never added or already removed."), *Processor->GetName());
	}
}

void FPhaseCoordinator::RefreshDynamicProcessorScheduling(UMassProcessor& Processor, const FPhaseHandle Phase)
{
	// Matches the register and unregister paths, which carry the same restriction pending the threading cleanup.
	check(IsInGameThread());

	if (ensureMsgf(IsValidHandle(Phase)
		, TEXT("%hs called with an invalid phase handle for processor %s"), __FUNCTION__, *Processor.GetName()))
	{
		PendingDynamicProcessors.Enqueue(Processor, Phase.GetIndex(), EDynamicProcessorOperationType::Refresh);
	}
}

void FPhaseCoordinator::RefreshDynamicProcessorSchedulingInternal(TNotNull<UMassProcessor*> Processor, const int32 PhaseIndex)
{
	check(IsInGameThread());

	int32 Index = INDEX_NONE;
	if (DynamicProcessors.Find(Processor, Index))
	{
		// dirty the phase the processor was actually registered with, for the same reason the unregister path does
		const int32 RegisteredPhaseIndex = DynamicProcessorPhaseIndices[Index];
		MarkPhaseGraphDirty(RegisteredPhaseIndex);

		// The queue caches the processor's thread requirement, so that copy has to be rebuilt as well.
		if (UE::Mass::Tweakables::bUseProcessingQueue && Phases.IsValidIndex(RegisteredPhaseIndex))
		{
			Phases[RegisteredPhaseIndex]->ProcessingQueue.MarkProcessorListDirty();
		}
	}
	else
	{
		checkf(false, TEXT("Unable to refresh Processor '%s', as it was never added or already removed."), *Processor->GetName());
	}
}

void FPhaseCoordinator::DrainPendingDynamicProcessorOperations()
{
	FDynamicProcessorOperation Operation;
	while (PendingDynamicProcessors.Dequeue(Operation))
	{
		switch (Operation.Type)
		{
		case EDynamicProcessorOperationType::Add:
			RegisterDynamicProcessorInternal(Operation.Processor.Get(), Operation.PhaseIndex);
			break;
		case EDynamicProcessorOperationType::Remove:
			UnregisterDynamicProcessorInternal(Operation.Processor.Get(), Operation.PhaseIndex);
			break;
		case EDynamicProcessorOperationType::Refresh:
			RefreshDynamicProcessorSchedulingInternal(Operation.Processor.Get(), Operation.PhaseIndex);
			break;
		default:
			checkf(false, TEXT("Unhandled dynamic processor operation type %d."), static_cast<int32>(Operation.Type));
			break;
		}
	}
}

void FPhaseCoordinator::MarkPhaseGraphDirty(const int32 PhaseIndex)
{
	if (ensureMsgf(GraphBuildStates.IsValidIndex(PhaseIndex)
		, TEXT("%hs called with out-of-range phase index %d (have %d phases)"), __FUNCTION__, PhaseIndex, GraphBuildStates.Num()))
	{
		GraphBuildStates[PhaseIndex].bProcessorsNeedRebuild = true;
	}
}

void FPhaseCoordinator::OnModulePackagesUnloaded(TConstArrayView<UPackage*> Packages)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhaseCoordinator::OnModulePackagesUnloaded);

	check(IsInGameThread());
	ensure(CurrentPhaseIndex == INDEX_NONE);

	const auto IsFromUnloadedPackage = [&Packages](const UObject* Object)
	{
		return Object && Packages.Contains(Object->GetClass()->GetPackage());
	};

	for (int32 PhaseIndex = 0; PhaseIndex < Phases.Num(); ++PhaseIndex)
	{
		FPhaseState& PhaseState = *Phases[PhaseIndex];
		bool bShouldRebuildProcessorsForThisPhase = false;

		// Clean up PhaseProcessor children first
		if (UMassCompositeProcessor* PhaseProcessor = PhaseState.PhaseProcessor)
		{
			TArray<const UMassProcessor*> ProcessorsToRemove;

			for (const UMassProcessor* Processor : PhaseProcessor->GetChildProcessorsView())
			{
				if (IsFromUnloadedPackage(Processor))
				{
					UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed processor %ls (%ls)"
						, *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName());

					ProcessorsToRemove.Add(Processor);
					bShouldRebuildProcessorsForThisPhase = true;
				}
			}

			for (const UMassProcessor* Processor : ProcessorsToRemove)
			{
				PhaseProcessor->RemoveChildProcessor(Processor);
			}
		}

		// Remove entries from PrunedProcessors
		TArray<TObjectPtr<UMassProcessor>>& PrunedProcessors = GraphBuildStates[PhaseIndex].LastResult.PrunedProcessors;
		for (int32 Index = PrunedProcessors.Num() - 1; Index >= 0; --Index)
		{
			const UMassProcessor* Processor = PrunedProcessors[Index];
			if (IsFromUnloadedPackage(Processor))
			{
				UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed pruned processor %ls (%ls)"
					, *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName());
				bShouldRebuildProcessorsForThisPhase = true;
				PrunedProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
			}
		}

		// If we find a discarded CDO among the seed processors, trigger a processors rebuild
		for (int32 Index = PhaseState.SeedProcessors.Num() - 1; Index >= 0; --Index)
		{
			const TObjectPtr<UMassProcessor>& CDO = PhaseState.SeedProcessors[Index];

			if (IsFromUnloadedPackage(CDO))
			{
				UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removing config CDO %ls (%ls)"
					, *CDO->GetName(), *CDO->GetClass()->GetPackage()->GetName());
				bShouldRebuildProcessorsForThisPhase = true;
				PhaseState.SeedProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
			}
		}

		// Trigger a rebuild if we needed it
		if (bShouldRebuildProcessorsForThisPhase)
		{
			GraphBuildStates[PhaseIndex].bProcessorsNeedRebuild = true;
		}
	}

	// Remove entries from PendingDynamicProcessors
	{
		TArray<FDynamicProcessorOperation> KeptOperations;
		FDynamicProcessorOperation Operation;
		while (PendingDynamicProcessors.Dequeue(Operation))
		{
			if (IsFromUnloadedPackage(Operation.Processor.Get()))
			{
				UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed pending dynamic processor %ls (%ls)"
					, *Operation.Processor->GetName(), *Operation.Processor->GetClass()->GetPackage()->GetName());
			}
			else
			{
				KeptOperations.Add(MoveTemp(Operation));
			}
		}
		for (FDynamicProcessorOperation& KeptOp : KeptOperations)
		{
			PendingDynamicProcessors.Enqueue(MoveTemp(KeptOp));
		}
	}

	// Remove entries from DynamicProcessors
	for (int32 Index = DynamicProcessors.Num() - 1; Index >= 0; --Index)
	{
		const UMassProcessor* Processor = DynamicProcessors[Index];
		if (IsFromUnloadedPackage(Processor))
		{
			UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed dynamic processor %ls (%ls)"
				, *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName());

			MarkPhaseGraphDirty(DynamicProcessorPhaseIndices[Index]);

			DynamicProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
			DynamicProcessorPhaseIndices.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		}
	}

	// Remove entries from RemovedDynamicProcessors
	for (int32 Index = RemovedDynamicProcessors.Num() - 1; Index >= 0; --Index)
	{
		const UMassProcessor* Processor = RemovedDynamicProcessors[Index].Get();
		if (IsFromUnloadedPackage(Processor))
		{
			UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed pruned dynamic processor %ls (%ls)"
				, *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName());
			RemovedDynamicProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);

			// There is no need to rebuild processors for this because it's beeing rebuilt anyway
		}
	}
}

void FPhaseCoordinator::OnNewArchetype(const FMassArchetypeHandle& NewArchetype)
{
	for (FPhaseGraphBuildState& GraphBuildState : GraphBuildStates)
	{
		GraphBuildState.bNewArchetypes = true;
	}
}

#if WITH_MASSENTITY_DEBUG
TConstArrayView<FPhaseCoordinator::FPhaseGraphBuildState> FPhaseCoordinator::DebugGetProcessingGraphBuildStates() const
{
	return GraphBuildStates;
}
#endif // WITH_MASSENTITY_DEBUG

} // namespace UE::Mass
