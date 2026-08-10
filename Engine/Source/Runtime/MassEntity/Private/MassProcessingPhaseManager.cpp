// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassProcessingPhaseManager.h"
#include "MassWorldUtils.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/Debugger.h"
#include "Mass/Processor.h"
#include "Mass/Executor.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassLogging.h"
#include "Engine/World.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityTrace.h"
#include "Mass/ProcessingContext.h"
#include "Misc/StringOutputDevice.h"
#include "Mass/ProcessingQueue.h"
#include "ObjectTraceDefines.h"
#if OBJECT_TRACE_ENABLED
#include "ObjectTrace.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassProcessingPhaseManager)

#define LOCTEXT_NAMESPACE "Mass"

DECLARE_CYCLE_STAT(TEXT("Mass Phase Tick"), STAT_Mass_PhaseTick, STATGROUP_Mass);
DECLARE_CYCLE_STAT(TEXT("Mass Phase Configure Pipeline Creation"), STAT_Mass_PhaseConfigurePipelineCreation, STATGROUP_Mass);

namespace UE::Mass::Tweakables
{
	bool bFullyParallel = MASS_DO_PARALLEL;
	bool bMakePrePhysicsTickFunctionHighPriority = true;
	bool bUseProcessingQueue = true;
	bool bIncrementalGraphInvalidation = false;

	FAutoConsoleVariableRef CVars[] = {
		{TEXT("mass.FullyParallel"), bFullyParallel, TEXT("Enables mass processing distribution to all available thread (via the task graph)")},
		{TEXT("mass.MakePrePhysicsTickFunctionHighPriority"), bMakePrePhysicsTickFunctionHighPriority, TEXT("Whether to make the PrePhysics tick function high priority - can minimise GameThread waits by starting parallel work as soon as possible")},
		{TEXT("mass.UseProcessingQueue"), bUseProcessingQueue, TEXT("Enable MassProcessingQueue for executing processing phases.")},
		{TEXT("mass.IncrementalGraphInvalidation"), bIncrementalGraphInvalidation, TEXT("When enabled, new archetypes trigger processing graph rebuilds only when they can affect the graph's shape (a pruned processor getting revived, or an archetype overlap appearing between processors with conflicting element access). When disabled, any new archetype invalidates the graphs.")},
	};
} // namespace UE::Mass::Tweakables

namespace UE::Mass::Private
{
	ETickingGroup PhaseToTickingGroup[static_cast<int32>(EMassProcessingPhase::MAX)]
	{
		ETickingGroup::TG_PrePhysics, // EMassProcessingPhase::PrePhysics
		ETickingGroup::TG_StartPhysics, // EMassProcessingPhase::StartPhysics
		ETickingGroup::TG_DuringPhysics, // EMassProcessingPhase::DuringPhysics
		ETickingGroup::TG_EndPhysics,	// EMassProcessingPhase::EndPhysics
		ETickingGroup::TG_PostPhysics,	// EMassProcessingPhase::PostPhysics
		ETickingGroup::TG_LastDemotable, // EMassProcessingPhase::FrameEnd
	};
} // namespace UE::Mass::Private

//----------------------------------------------------------------------//
//  FMassProcessingPhase
//----------------------------------------------------------------------//
FMassProcessingPhase::FMassProcessingPhase()
{
	bCanEverTick = true;
	bStartWithTickEnabled = false;
	SupportedTickTypes = (1 << LEVELTICK_All) | (1 << LEVELTICK_TimeOnly);
}

void FMassProcessingPhase::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	if (ShouldTick(TickType) == false)
	{
		return;
	}

	SCOPE_CYCLE_COUNTER(STAT_Mass_PhaseTick);
	SCOPE_CYCLE_COUNTER(STAT_Mass_Total);

	checkf(PhaseManager, TEXT("Manager is null which is not a supported case. Either this FMassProcessingPhase has not been initialized properly or it's been left dangling after the FMassProcessingPhase owner got destroyed."));

	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("FMassProcessingPhase::ExecuteTick %s"), *UEnum::GetValueAsString(Phase)));

	PhaseManager->OnPhaseStart(*this);
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/PhaseStartDelegate"));
		OnPhaseStart.Broadcast(DeltaTime);
	}

	check(PhaseProcessor);

	FMassEntityManager& EntityManager = PhaseManager->GetEntityManagerRef();

	if (bRunInParallelMode && UE::Mass::Tweakables::bUseProcessingQueue && PhaseManager->IsPaused() == false)
	{
		ObserversLockPtr = EntityManager.GetOrMakeObserversLock().ToSharedPtr();
		bool bWorkRequested = false;
		if (PhaseProcessor->IsEmpty() == false)
		{
			FMassProcessingContext Context(EntityManager, DeltaTime);
			auto OnProcessingDone = [this, DeltaTime]()
				{
					OnParallelExecutionDone(DeltaTime);
				};
			auto OnPreCommandFlush = [this]()
				{
					ObserversLockPtr = nullptr;
				};
			const FGraphEventRef CleanupEvent = ProcessingQueue.Execute_GetEventRef(MoveTemp(Context), OnProcessingDone, CurrentThread, OnPreCommandFlush
				, PhaseManager->ShouldBlockMainThreadDuringProcessing());
			if (CleanupEvent.IsValid())
			{
				MyCompletionGraphEvent->DontCompleteUntil(CleanupEvent);
				bWorkRequested = true;
			}
		}
		if (bWorkRequested == false)
		{
			ObserversLockPtr = nullptr;
			OnParallelExecutionDone(DeltaTime);
		}
	}
	else if (bRunInParallelMode && PhaseManager->IsPaused() == false)
	{
		bool bWorkRequested = false;
		if (PhaseProcessor->IsEmpty() == false)
		{
			ObserversLockPtr = EntityManager.GetOrMakeObserversLock().ToSharedPtr();
			FMassProcessingContext Context(EntityManager, DeltaTime);

			auto OnProcessingDone = [this, DeltaTime]()
				{
					OnParallelExecutionDone(DeltaTime);
				};

			auto OnPreCommandFlush = [this]()
				{
					ObserversLockPtr = nullptr;
				};

			const FGraphEventRef PipelineCompletionEvent = UE::Mass::Executor::TriggerParallelTasks(*PhaseProcessor, MoveTemp(Context),
				OnProcessingDone, CurrentThread, OnPreCommandFlush);
			if (PipelineCompletionEvent.IsValid())
			{
				MyCompletionGraphEvent->DontCompleteUntil(PipelineCompletionEvent);
				bWorkRequested = true;
			}
		}
		if (bWorkRequested == false)
		{
			ObserversLockPtr = nullptr;
			OnParallelExecutionDone(DeltaTime);
		}
	}
	else
	{
		if (PhaseManager->IsPaused() == false)
		{
			ObserversLockPtr = EntityManager.GetOrMakeObserversLock().ToSharedPtr();
			// note that it's important to create the processing context in this scope
			// so that it wraps up its destruction before we call OnPhaseEnd, which in turn will cause
			// the main EntityManager's command buffer to flush
			FMassProcessingContext Context(EntityManager, DeltaTime);
			UE::Mass::Executor::Run(*PhaseProcessor, Context);

			// release the observer lock before the FMassProcessingContext is destroyed and commands are flushed
			ObserversLockPtr = nullptr;

		}

		{
			LLM_SCOPE_BYNAME(TEXT("Mass/PhaseEndDelegate"));
			OnPhaseEnd.Broadcast(DeltaTime);
		}
		PhaseManager->OnPhaseEnd(*this);
	}
}

void FMassProcessingPhase::OnParallelExecutionDone(const float DeltaTime)
{
	ObserversLockPtr = nullptr;
	{
		LLM_SCOPE_BYNAME(TEXT("Mass/PhaseEndDelegate"));
		OnPhaseEnd.Broadcast(DeltaTime);
	}
	check(PhaseManager);
	PhaseManager->OnPhaseEnd(*this);
}

FString FMassProcessingPhase::DiagnosticMessage()
{
	return (PhaseManager ? PhaseManager->GetName() : TEXT("NULL-MassProcessingPhaseManager")) + TEXT("[ProcessingPhaseTick]");
}

FName FMassProcessingPhase::DiagnosticContext(bool bDetailed)
{
	return TEXT("MassProcessingPhase");
}

void FMassProcessingPhase::Initialize(FMassProcessingPhaseManager& InPhaseManager, const EMassProcessingPhase InPhase, const ETickingGroup InTickGroup, UMassCompositeProcessor& InPhaseProcessor)
{
	PhaseManager = &InPhaseManager;
	Phase = InPhase;
	TickGroup = InTickGroup;
	PhaseProcessor = &InPhaseProcessor;
}

//----------------------------------------------------------------------//
// FPhaseProcessorConfigurator
//----------------------------------------------------------------------//
void FMassPhaseProcessorConfigurationHelper::Configure(TArrayView<UMassProcessor* const> DynamicProcessors, TArray<TWeakObjectPtr<UMassProcessor>>& InOutRemovedDynamicProcessors
	, EProcessorExecutionFlags InWorldExecutionFlags, const TSharedRef<FMassEntityManager>& EntityManager
	, FMassProcessorDependencySolver::FResult& InOutOptionalResult)
{
	FMassRuntimePipeline TmpPipeline(PhaseProcessor.GetChildProcessorsView(), InWorldExecutionFlags);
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
			if (Processor->GetProcessingPhase() == Phase)
			{
				TmpPipeline.AppendUniqueProcessor(*Processor);
			}
		}

		UObject* Owner = EntityManager->GetOwner();
		check(Owner);
		// @todo consider doing this only during initial config.
		TmpPipeline.AppendUniqueRuntimeProcessorCopies(PhaseConfig.ProcessorCDOs, *Owner, EntityManager);
	}

	TArray<FMassProcessorOrderInfo> SortedProcessors;
	FMassProcessorDependencySolver Solver(TmpPipeline.GetMutableProcessors(), bIsGameRuntime);

	Solver.ResolveDependencies(SortedProcessors, EntityManager, &InOutOptionalResult);

	PhaseProcessor.UpdateProcessorsCollection(SortedProcessors, InWorldExecutionFlags);

#if WITH_MASSENTITY_DEBUG
	for (const FMassProcessorOrderInfo& ProcessorOrderInfo : SortedProcessors)
	{
		TmpPipeline.RemoveProcessor(*ProcessorOrderInfo.Processor);
	}

	if (TmpPipeline.Num())
	{
		UE_MASS_DEBUG_LOG(&PhaseProcessor, LogMass, Verbose, TEXT("Discarding processors due to not having anything to do (no relevant Archetypes):"));
		for (UMassProcessor* Processor : TmpPipeline.GetProcessors())
		{
			UE_MASS_DEBUG_LOG(&PhaseProcessor, LogMass, Verbose, TEXT("\t%s"), *Processor->GetProcessorName());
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
// FMassProcessingPhaseManager::FPhaseGraphBuildState
//----------------------------------------------------------------------//
void FMassProcessingPhaseManager::FPhaseGraphBuildState::Reset()
{
	LastResult.Reset();
	bInitialized = false;
}

//----------------------------------------------------------------------//
// FMassProcessingPhaseManager
//----------------------------------------------------------------------//
FMassProcessingPhaseManager::FMassProcessingPhaseManager(EProcessorExecutionFlags InProcessorExecutionFlags)
	: ProcessorExecutionFlags(InProcessorExecutionFlags)
{
#if WITH_MASSENTITY_DEBUG
	OnDebugEntityManagerInitializedHandle = FMassDebugger::OnEntityManagerInitialized.AddRaw(this, &FMassProcessingPhaseManager::OnDebugEntityManagerInitialized);
	OnDebugEntityManagerDeinitializedHandle = FMassDebugger::OnEntityManagerInitialized.AddRaw(this, &FMassProcessingPhaseManager::OnDebugEntityManagerDeinitialized);
#endif // WITH_MASSENTITY_DEBUG
}

void FMassProcessingPhaseManager::Initialize(UObject& InOwner, TConstArrayView<FMassProcessingPhaseConfig> InProcessingPhasesConfig, const FString& DependencyGraphFileName)
{
	UWorld* World = InOwner.GetWorld();

	Owner = &InOwner;
	ProcessingPhasesConfig = InProcessingPhasesConfig;

	ProcessorExecutionFlags = UE::Mass::Utils::DetermineProcessorExecutionFlags(World, ProcessorExecutionFlags);
	const uint8 SupportedTickTypes = UE::Mass::Utils::DetermineProcessorSupportedTickTypes(World);

	for (int32 PhaseAsInt = 0; PhaseAsInt < static_cast<int32>(EMassProcessingPhase::MAX); ++PhaseAsInt)
	{
		const EMassProcessingPhase Phase = static_cast<EMassProcessingPhase>(PhaseAsInt);
		FMassProcessingPhase& ProcessingPhase = ProcessingPhases[PhaseAsInt];

		UMassCompositeProcessor* PhaseProcessor = NewObject<UMassCompositeProcessor>(&InOwner, UMassCompositeProcessor::StaticClass()
			, *FString::Printf(TEXT("ProcessingPhase_%s"), *UEnum::GetDisplayValueAsText(Phase).ToString()));

		check(PhaseProcessor);
		ProcessingPhase.Initialize(*this, Phase, UE::Mass::Private::PhaseToTickingGroup[PhaseAsInt], *PhaseProcessor);
		ProcessingPhase.SupportedTickTypes = SupportedTickTypes;

		UE_MASS_DEBUG_REDIRECT(PhaseProcessor, &InOwner);
		PhaseProcessor->SetProcessingPhase(Phase);
		PhaseProcessor->SetGroupName(FName(FString::Printf(TEXT("%s Group"), *UEnum::GetDisplayValueAsText(Phase).ToString())));

#if WITH_MASSENTITY_DEBUG
		FStringOutputDevice Ar;
		PhaseProcessor->DebugOutputDescription(Ar);
		UE_MASS_DEBUG_LOG(&InOwner, LogMass, Verbose, TEXT("Setting new group processor for phase %s:\n%s"), *UEnum::GetValueAsString(Phase), *Ar);
#endif // WITH_MASSENTITY_DEBUG
	}

	if (!ModulesUnloadedHandle.IsValid())
	{
		ModulesUnloadedHandle = FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.AddRaw(this, &FMassProcessingPhaseManager::OnModulePackagesUnloaded);
	}

	bIsAllowedToTick = true;

	UE_LOGF(LogMass, Log, "FMassProcessingPhaseManager::Initialize complete. bUseProcessingQueue=%ls", UE::Mass::Tweakables::bUseProcessingQueue ? TEXT("true") : TEXT("false"));
}

FMassProcessingPhaseManager::~FMassProcessingPhaseManager()
{
	// Mirrors Deinitialize's removal: an initialized phase manager destroyed without a Deinitialize call must not
	// leave a raw `this` registered on a global delegate - the next compiled-in-UObjects-removed broadcast would
	// call into freed memory.
	if (ModulesUnloadedHandle.IsValid())
	{
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(ModulesUnloadedHandle);
		ModulesUnloadedHandle.Reset();
	}
}

void FMassProcessingPhaseManager::Deinitialize()
{
	for (FMassProcessingPhase& Phase : ProcessingPhases)
	{
		Phase.PhaseProcessor = nullptr;
	}

	DynamicProcessors.Reset();

	for (FPhaseGraphBuildState& GraphBuildState : ProcessingGraphBuildStates)
	{
		GraphBuildState.Reset();
	}

	// manually deque all the queues, since there's no guarantee that this
	// FMassProcessingPhaseManager instance is getting destroyed right after this call
	FDynamicProcessorOperation DummyElement;
	for (TMpscQueue<FDynamicProcessorOperation>& Queue : PendingDynamicProcessors)
	{
		while (Queue.Dequeue(DummyElement))
		{
			// empty on purpose
		}
	}

	if (ModulesUnloadedHandle.IsValid())
	{
		FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Remove(ModulesUnloadedHandle);
		ModulesUnloadedHandle.Reset();
	}
}

const FGraphEventRef& FMassProcessingPhaseManager::TriggerPhase(const EMassProcessingPhase Phase, const float DeltaTime
	, const FGraphEventRef& MyCompletionGraphEvent, ENamedThreads::Type CurrentThread)
{
	check(Phase != EMassProcessingPhase::MAX);

	if (bIsAllowedToTick)
	{
		ProcessingPhases[static_cast<int32>(Phase)].ExecuteTick(DeltaTime, LEVELTICK_All, CurrentThread, MyCompletionGraphEvent);
	}

	return MyCompletionGraphEvent;
}

void FMassProcessingPhaseManager::Start(UWorld& World)
{
	UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(&World);

	if (ensure(EntitySubsystem))
	{
		Start(EntitySubsystem->GetMutableEntityManager().AsShared());
	}
	else
	{
		UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Error, TEXT("Called %s while missing the EntitySubsystem"), ANSI_TO_TCHAR(__FUNCTION__));
	}
}

void FMassProcessingPhaseManager::Start(const TSharedRef<FMassEntityManager>& InEntityManager)
{
	EntityManager = InEntityManager;

#if WITH_MASSENTITY_DEBUG
	FMassDebugger::RegisterProcessorDataProvider(TEXT("Phase-executed processors"), InEntityManager, [WeakThis = AsWeak()](TArray<const UMassProcessor*>& OutProcessors)
	{
		if (TSharedPtr<FMassProcessingPhaseManager> SharedThis = WeakThis.Pin())
		{
			for (const FMassProcessingPhase& Phase : SharedThis->ProcessingPhases)
			{
				OutProcessors.Add(Phase.DebugGetPhaseProcessor());
				OutProcessors.Append(Phase.DebugGetPhaseProcessor()->GetChildProcessorsView());
			}
		}
	});

	FMassDebugger::RegisterProcessorDataProvider(TEXT("Pruned processors"), InEntityManager, [WeakThis = AsWeak()](TArray<const UMassProcessor*>& OutProcessors)
	{
		if (TSharedPtr<FMassProcessingPhaseManager> SharedThis = WeakThis.Pin())
		{
			TConstArrayView<FPhaseGraphBuildState> BuildStates = SharedThis->DebugGetProcessingGraphBuildStates();
			for (const FPhaseGraphBuildState& State : BuildStates)
			{
				OutProcessors.Append(ObjectPtrDecay(State.LastResult.PrunedProcessors));
			}
		}
	});
#endif // WITH_MASSENTITY_DEBUG

	OnNewArchetypeHandle = EntityManager->GetOnNewArchetypeEvent().AddRaw(this, &FMassProcessingPhaseManager::OnNewArchetype);

	if (UWorld* World = EntityManager->GetWorld())
	{
		EnableTickFunctions(*World);
	}

	bIsAllowedToTick = true;
}

void FMassProcessingPhaseManager::AddReferencedObjects(FReferenceCollector& Collector)
{
	// When adding new members holding object lifetimes, make sure to also keep OnModulePackagesUnloaded in sync!

	for (FMassProcessingPhase& Phase : ProcessingPhases)
	{
		if (Phase.PhaseProcessor)
		{
			Collector.AddReferencedObject(Phase.PhaseProcessor);
		}
	}

	auto NullProcessorRemover = [](const TObjectPtr<UMassProcessor>& Processor)
	{
		return !Processor;
	};

	check(DynamicProcessors.RemoveAllSwap(NullProcessorRemover) == 0);
	Collector.AddStableReferenceArray(&DynamicProcessors);

	// we also need to store our pruned processors
	for (FPhaseGraphBuildState& GraphBuildState : ProcessingGraphBuildStates)
	{
		check(GraphBuildState.LastResult.PrunedProcessors.RemoveAllSwap(NullProcessorRemover) == 0);
		Collector.AddStableReferenceArray(&GraphBuildState.LastResult.PrunedProcessors);
	}
}

void FMassProcessingPhaseManager::EnableTickFunctions(const UWorld& World)
{
	check(EntityManager);

	const bool bIsGameWorld = World.IsGameWorld();

	for (FMassProcessingPhase& Phase : ProcessingPhases)
	{
		if (UE::Mass::Tweakables::bMakePrePhysicsTickFunctionHighPriority && (Phase.Phase == EMassProcessingPhase::PrePhysics))
		{
			constexpr bool bHighPriority = true;
			Phase.SetPriorityIncludingPrerequisites(bHighPriority);
		}

		Phase.RegisterTickFunction(World.PersistentLevel);
		Phase.SetTickFunctionEnable(true);
#if WITH_MASSENTITY_DEBUG
		if (Phase.PhaseProcessor && bIsGameWorld)
		{
			// not logging this in the editor mode since it messes up the game-recorded vislog display (with its progressively larger timestamp)
			FStringOutputDevice Ar;
			Phase.PhaseProcessor->DebugOutputDescription(Ar);
			UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Log, TEXT("Enabling phase %s tick:\n%s")
				, *UEnum::GetValueAsString(Phase.Phase), *Ar);
		}
#endif // WITH_MASSENTITY_DEBUG
	}

	if (bIsGameWorld)
	{
		// not logging this in the editor mode since it messes up the game-recorded vislog display (with its progressively larger timestamp)
		UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Log, TEXT("MassProcessingPhaseManager %s.%s has been started")
			, *GetNameSafe(Owner.Get()), *GetName());
	}
}

void FMassProcessingPhaseManager::Stop()
{
	bIsAllowedToTick = false;

	if (EntityManager)
	{
		EntityManager->GetOnNewArchetypeEvent().Remove(OnNewArchetypeHandle);
		EntityManager.Reset();
	}

	for (FMassProcessingPhase& Phase : ProcessingPhases)
	{
		Phase.SetTickFunctionEnable(false);
	}

	if (UObject* LocalOwner = Owner.Get())
	{
		UWorld* World = LocalOwner->GetWorld();
		if (World && World->IsGameWorld())
		{
			// not logging this in editor mode since it messes up the game-recorded vislog display (with its progressively larger timestamp)
			UE_MASS_DEBUG_LOG(LocalOwner, LogMass, Log, TEXT("MassProcessingPhaseManager %s.%s has been stopped")
				, *GetNameSafe(LocalOwner), *GetName());
		}
	}
}

void FMassProcessingPhaseManager::Pause()
{
	check(IsInGameThread());

	if (bIsPaused == false)
	{
		bIsPauseTogglePending = true;

		UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Log, TEXT("Scheduling Pause for next FrameEnd phase"));
	}
}

void FMassProcessingPhaseManager::Resume()
{
	check(IsInGameThread());

	if (bIsPaused == true)
	{
		bIsPauseTogglePending = true;

		UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Log, TEXT("Scheduling Resume for next PrePhysics phase"));
	}
}

void FMassProcessingPhaseManager::OnPhaseStart(FMassProcessingPhase& Phase)
{
	ensure(CurrentPhase == EMassProcessingPhase::MAX);
	CurrentPhase = Phase.Phase;

	const int32 PhaseAsInt = static_cast<int32>(Phase.Phase);

	// The VERY FIRST thing we do in the first phase is to change the Pause state if needed.
	// This way any code that depends on knowing the pause state (if any) gets consistent results.
	if (bIsPauseTogglePending && bIsPaused == true && PhaseAsInt == 0)
	{
		bIsPaused = false;
		bIsPauseTogglePending = false;

		UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Log, TEXT("Phase Processing is now Resumed"));
	}

	// switch between parallel and single-thread versions only after a given batch of processing has been wrapped up
	if (Phase.IsConfiguredForParallelMode() != UE::Mass::Tweakables::bFullyParallel)
	{
		if (UE::Mass::Tweakables::bFullyParallel)
		{
			Phase.ConfigureForParallelMode();
		}
		else
		{
			Phase.ConfigureForSingleThreadMode();
		}
	}

	if (PendingDynamicProcessors[PhaseAsInt].IsEmpty() == false)
	{
		HandlePendingDynamicProcessorOperations(PhaseAsInt);
	}

#if OBJECT_TRACE_ENABLED
	UE_TRACE_MASS_SET_RECORDING_TIME(FObjectTrace::GetWorldElapsedTime(EntityManager->GetWorld()))
#endif

	UE_TRACE_MASS_PHASE_BEGIN(PhaseAsInt)

	if (Owner.IsValid()
		&& ensure(Phase.Phase != EMassProcessingPhase::MAX)
		&& (ProcessingGraphBuildStates[PhaseAsInt].bNewArchetypes || ProcessingGraphBuildStates[PhaseAsInt].bProcessorsNeedRebuild)
		// if not a valid index then we're not able to recalculate dependencies
		&& ensure(ProcessingPhasesConfig.IsValidIndex(PhaseAsInt)))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("Mass Rebuild Phase Graph");

		FPhaseGraphBuildState& GraphBuildState = ProcessingGraphBuildStates[PhaseAsInt];
		UMassCompositeProcessor* PhaseProcessor = ProcessingPhases[PhaseAsInt].PhaseProcessor;
		check(PhaseProcessor);
		// phase callbacks only run between Start and Stop, which bound the entity manager's lifetime here - and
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
				bResultUpToDate = FMassProcessorDependencySolver::IsResultUpToDateIncremental(GraphBuildState.LastResult, PhaseProcessor->GetChildProcessorsView(), EntityManager.ToSharedRef());
			}
			else
			{
				bResultUpToDate = FMassProcessorDependencySolver::IsResultUpToDate(GraphBuildState.LastResult, EntityManager);
			}
		}

		if (bResultUpToDate == false)
		{
			FMassPhaseProcessorConfigurationHelper Configurator(*PhaseProcessor, ProcessingPhasesConfig[PhaseAsInt], *Owner.Get(), Phase.Phase);
			Configurator.Configure(DynamicProcessors, RemovedDynamicProcessors, ProcessorExecutionFlags, EntityManager.ToSharedRef(), GraphBuildState.LastResult);

			GraphBuildState.bInitialized = true;

			if (UE::Mass::Tweakables::bUseProcessingQueue)
			{
				UE::Mass::FProcessingQueue& PhaseQueue = ProcessingPhases[PhaseAsInt].ProcessingQueue;
				TConstArrayView<UMassProcessor*> Processors = PhaseProcessor->GetChildProcessorsView();
				PhaseQueue.SetProcessors(Processors);
			}

#if WITH_MASSENTITY_DEBUG
			UObject* OwnerPtr = Owner.Get();
			// print it all out to vislog
			UE_MASS_DEBUG_LOG(OwnerPtr, LogMass, Verbose, TEXT("Phases initialization done. Current composition:"));

			FStringOutputDevice OutDescription;
			PhaseProcessor->DebugOutputDescription(OutDescription);
			UE_MASS_DEBUG_LOG(OwnerPtr, LogMass, Verbose, TEXT("--- %s"), *OutDescription);
			OutDescription.Reset();
#endif // WITH_MASSENTITY_DEBUG
		}

		ProcessingGraphBuildStates[PhaseAsInt].bProcessorsNeedRebuild = false;
		ProcessingGraphBuildStates[PhaseAsInt].bNewArchetypes = false;
	}
}

void FMassProcessingPhaseManager::OnPhaseEnd(FMassProcessingPhase& Phase)
{
	ensure(CurrentPhase == Phase.Phase);
	UE_TRACE_MASS_PHASE_END(static_cast<int32>(CurrentPhase))
	CurrentPhase = EMassProcessingPhase::MAX;

	// The VERY LAST thing we do in FrameEnd is change the Pause state if needed.
	// This way any code that depends on knowing the pause state (if any) gets consistent results.
	if (bIsPauseTogglePending && bIsPaused == false
		&& Phase.Phase == EMassProcessingPhase::FrameEnd)
	{
		bIsPaused = true;
		bIsPauseTogglePending = false;

#if WITH_MASSENTITY_DEBUG
		UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Log, TEXT("Phase Processing is now Paused"));
#endif // WITH_MASSENTITY_DEBUG
	}

	if (GetEntityManagerRef().Defer().HasPendingCommands())
	{
		GetEntityManagerRef().FlushCommands();
	}
}

FString FMassProcessingPhaseManager::GetName() const
{
	return GetNameSafe(Owner.Get()) + TEXT("_MassProcessingPhaseManager");
}

void FMassProcessingPhaseManager::RegisterDynamicProcessor(UMassProcessor& Processor)
{
	// TODO: registration used to be threadable and should be made that way again.
	check(IsInGameThread());

	if (ensureMsgf(Processor.GetProcessingPhase() != EMassProcessingPhase::MAX
		, TEXT("%hs, Misconfigured processor %s, marked as ProcessingPhase == MAX"), __FUNCTION__, *Processor.GetName()))
	{
		PendingDynamicProcessors[static_cast<int32>(Processor.GetProcessingPhase())].Enqueue(&Processor, EDynamicProcessorOperationType::Add);
	}
}

void FMassProcessingPhaseManager::RegisterDynamicProcessorInternal(TNotNull<UMassProcessor*> Processor)
{
	// TODO: registration used to be threadable and should be made that way again.
	check(IsInGameThread());

	if (Processor->IsInitialized() == false)
	{
		check(EntityManager->GetOwner());
		Processor->CallInitialize(EntityManager->GetOwner(), EntityManager.ToSharedRef());
	}
	DynamicProcessors.Add(Processor);
	Processor->MarkAsDynamic();
}

void FMassProcessingPhaseManager::UnregisterDynamicProcessor(UMassProcessor& Processor)
{
	// TODO: unregistration used to be threadable and should be made that way again.
	check(IsInGameThread());

	if (ensureMsgf(Processor.GetProcessingPhase() != EMassProcessingPhase::MAX
		, TEXT("%hs, Misconfigured processor %s, marked as ProcessingPhase == MAX"), __FUNCTION__, *Processor.GetName()))
	{
		PendingDynamicProcessors[static_cast<int32>(Processor.GetProcessingPhase())].Enqueue(&Processor, EDynamicProcessorOperationType::Remove);
	}
}

void FMassProcessingPhaseManager::UnregisterDynamicProcessorInternal(TNotNull<UMassProcessor*> Processor)
{
	// TODO: unregistration used to be threadable and should be made that way again.
	check(IsInGameThread());

	int32 Index = INDEX_NONE;
	if (DynamicProcessors.Find(Processor, Index))
	{
		DynamicProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		ProcessingGraphBuildStates[static_cast<int32>(Processor->GetProcessingPhase())].bProcessorsNeedRebuild = true;

		// it's possible that the given dynamic processor is a part of processing graph at the moment
		// we need to store the information about its removal and use it when rebuilding the graph next time around.
		RemovedDynamicProcessors.Add(Processor);
	}
	else
	{
		checkf(false, TEXT("Unable to remove Processor '%s', as it was never added or already removed."), *Processor->GetName());
	}
}

void FMassProcessingPhaseManager::HandlePendingDynamicProcessorOperations(const int32 PhaseIndex)
{
	bool bWorkDone = false;
	FDynamicProcessorOperation Operation;
	while (PendingDynamicProcessors[PhaseIndex].Dequeue(Operation))
	{
		if (Operation.Get<1>() == EDynamicProcessorOperationType::Add)
		{
			RegisterDynamicProcessorInternal(Operation.Get<0>().Get());
		}
		else
		{
			UnregisterDynamicProcessorInternal(Operation.Get<0>().Get());
		}
		bWorkDone = true;
	}

	if (bWorkDone)
	{
		ProcessingGraphBuildStates[PhaseIndex].bProcessorsNeedRebuild = bWorkDone;
	}
}

void FMassProcessingPhaseManager::OnModulePackagesUnloaded(TConstArrayView<UPackage*> Packages)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMassProcessingPhaseManager::OnModulePackagesUnloaded);

	check(IsInGameThread());
	ensure(CurrentPhase == EMassProcessingPhase::MAX);

	const auto IsFromUnloadedPackage = [&Packages](const UObject* Object)
	{
		return Object && Packages.Contains(Object->GetClass()->GetPackage());
	};

	for (int32 PhaseAsInt = 0; PhaseAsInt < static_cast<int32>(EMassProcessingPhase::MAX); ++PhaseAsInt)
	{
		bool bShouldRebuildProcessorsForThisPhase = false;

		// Clean up PhaseProcessor children first
		if (UMassCompositeProcessor* PhaseProcessor = ProcessingPhases[PhaseAsInt].PhaseProcessor)
		{
			TArray<const UMassProcessor*> ProcessorsToRemove;

			for (const UMassProcessor* Processor : PhaseProcessor->GetChildProcessorsView())
			{
				if (IsFromUnloadedPackage(Processor))
				{
					UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed processor %ls (%ls)", *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName());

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
		TArray<TObjectPtr<UMassProcessor>>& PrunedProcessors = ProcessingGraphBuildStates[PhaseAsInt].LastResult.PrunedProcessors;
		for (int32 Index = PrunedProcessors.Num() - 1; Index >= 0; --Index)
		{
			const UMassProcessor* Processor = PrunedProcessors[Index];
			if (IsFromUnloadedPackage(Processor))
			{
				UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed pruned processor %ls (%ls)", *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName());
				bShouldRebuildProcessorsForThisPhase = true;
				PrunedProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
			}
		}

		// If we find a discarded CDO in any processing phase, trigger a processors rebuild
		if (ensure(ProcessingPhasesConfig.IsValidIndex(PhaseAsInt)))
		{
			for (int32 Index = ProcessingPhasesConfig[PhaseAsInt].ProcessorCDOs.Num() - 1; Index >= 0; --Index)
			{
				const TObjectPtr<UMassProcessor>& CDO = ProcessingPhasesConfig[PhaseAsInt].ProcessorCDOs[Index];

				if (IsFromUnloadedPackage(CDO))
				{
					UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removing config CDO %ls (%ls)", *CDO->GetName(), *CDO->GetClass()->GetPackage()->GetName());
					bShouldRebuildProcessorsForThisPhase = true;
					ProcessingPhasesConfig[PhaseAsInt].ProcessorCDOs.RemoveAtSwap(Index, 1, EAllowShrinking::No);
				}
			}
		}

		// Remove entries from PendingDynamicProcessors
		TArray<FDynamicProcessorOperation> KeptOperations;
		FDynamicProcessorOperation Operation;
		while (PendingDynamicProcessors[PhaseAsInt].Dequeue(Operation))
		{
			if (IsFromUnloadedPackage(Operation.Get<0>().Get()))
			{
				UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed pending dynamic processor %ls (%ls)", *Operation.Get<0>()->GetName(), *Operation.Get<0>()->GetClass()->GetPackage()->GetName());
			}
			else
			{
				KeptOperations.Add(MoveTemp(Operation));
			}
		}
		for (FDynamicProcessorOperation& KeptOp : KeptOperations)
		{
			PendingDynamicProcessors[PhaseAsInt].Enqueue(MoveTemp(KeptOp));
		}

		// Trigger a rebuild if we needed it
		if (bShouldRebuildProcessorsForThisPhase)
		{
			ProcessingGraphBuildStates[PhaseAsInt].bProcessorsNeedRebuild = true;
		}
	}

	// Remove entries from DynamicProcessors
	for (int32 Index = DynamicProcessors.Num() - 1; Index >= 0; --Index)
	{
		const UMassProcessor* Processor = DynamicProcessors[Index];
		if (IsFromUnloadedPackage(Processor))
		{
			UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed dynamic processor %ls (%ls)", *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName());

			const EMassProcessingPhase ProcessorPhase = Processor->GetProcessingPhase();
			if (ProcessorPhase < EMassProcessingPhase::MAX)
			{
				ProcessingGraphBuildStates[static_cast<int32>(ProcessorPhase)].bProcessorsNeedRebuild = true;
			}

			DynamicProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);
		}
	}

	// Remove entries from RemovedDynamicProcessors
	for (int32 Index = RemovedDynamicProcessors.Num() - 1; Index >= 0; --Index)
	{
		const UMassProcessor* Processor = RemovedDynamicProcessors[Index].Get();
		if (IsFromUnloadedPackage(Processor))
		{
			UE_LOGF(LogMass, Verbose, "OnModulePackagesUnloaded: removed pruned dynamic processor %ls (%ls)", *Processor->GetName(), *Processor->GetClass()->GetPackage()->GetName());
			RemovedDynamicProcessors.RemoveAtSwap(Index, 1, EAllowShrinking::No);

			// There is no need to rebuild processors for this because it's beeing rebuilt anyway
		}
	}
}

void FMassProcessingPhaseManager::OnNewArchetype(const FMassArchetypeHandle& NewArchetype)
{
	for (FPhaseGraphBuildState& GraphBuildState : ProcessingGraphBuildStates)
	{
		GraphBuildState.bNewArchetypes = true;
	}
}

#if WITH_MASSENTITY_DEBUG
void FMassProcessingPhaseManager::OnDebugEntityManagerInitialized(const FMassEntityManager& InEntityManager)
{

}

void FMassProcessingPhaseManager::OnDebugEntityManagerDeinitialized(const FMassEntityManager& InEntityManager)
{

}
#endif // WITH_MASSENTITY_DEBUG

#undef LOCTEXT_NAMESPACE
