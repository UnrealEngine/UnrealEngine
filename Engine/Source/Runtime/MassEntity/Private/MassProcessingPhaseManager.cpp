// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassProcessingPhaseManager.h"
#include "MassWorldUtils.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/Debugger.h"
#include "Mass/Processor.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityTrace.h"
#include "MassEntitySubsystem.h"
#include "MassLogging.h"
#include "Engine/World.h"
#include "Misc/StringOutputDevice.h"
#include "ObjectTraceDefines.h"
#if OBJECT_TRACE_ENABLED
#include "ObjectTrace.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassProcessingPhaseManager)

namespace UE::Mass::Tweakables
{
	bool bMakePrePhysicsTickFunctionHighPriority = true;

	namespace
	{
	FAutoConsoleVariableRef CVars[] = {
		{TEXT("mass.MakePrePhysicsTickFunctionHighPriority"), bMakePrePhysicsTickFunctionHighPriority, TEXT("Whether to make the PrePhysics tick function high priority - can minimise GameThread waits by starting parallel work as soon as possible")},
	};
	} // anonymous namespace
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

	TArray<UE::Mass::FPhaseDescriptor> BuildCanonicalPhaseDescriptors(TConstArrayView<FMassProcessingPhaseConfig> ProcessingPhasesConfig)
	{
		TArray<UE::Mass::FPhaseDescriptor> PhaseDescriptors;
		PhaseDescriptors.AddDefaulted(static_cast<int32>(EMassProcessingPhase::MAX));

		for (int32 PhaseAsInt = 0; PhaseAsInt < static_cast<int32>(EMassProcessingPhase::MAX); ++PhaseAsInt)
		{
			const EMassProcessingPhase Phase = static_cast<EMassProcessingPhase>(PhaseAsInt);
			UE::Mass::FPhaseDescriptor& Descriptor = PhaseDescriptors[PhaseAsInt];
			// deliberately the raw enum entry name, not display text - phase names key FindPhaseByName and the
			// ProcessingPhase_* object names, so they must not vary with the editor locale
			Descriptor.Name = FName(StaticEnum<EMassProcessingPhase>()->GetNameStringByValue(PhaseAsInt));
			Descriptor.WellKnownPhase = Phase;
			if (ProcessingPhasesConfig.IsValidIndex(PhaseAsInt))
			{
				Descriptor.GroupClass = ProcessingPhasesConfig[PhaseAsInt].PhaseGroupClass;
				Descriptor.SeedProcessors = ObjectPtrDecay(ProcessingPhasesConfig[PhaseAsInt].ProcessorCDOs);
			}
			// the canonical phases form the world-tick cycle: pending pause toggles latch at the cycle boundaries
			Descriptor.bIsCycleStart = (Phase == EMassProcessingPhase::PrePhysics);
			Descriptor.bIsCycleEnd = (Phase == EMassProcessingPhase::FrameEnd);
		}

		return PhaseDescriptors;
	}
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

	checkf(PhaseManager, TEXT("Manager is null which is not a supported case. Either this FMassProcessingPhase has not been initialized properly or it's been left dangling after the FMassProcessingPhase owner got destroyed."));

	PhaseManager->ExecutePhaseFromTick(*this, DeltaTime, CurrentThread, MyCompletionGraphEvent);
}

FString FMassProcessingPhase::DiagnosticMessage()
{
	return (PhaseManager ? PhaseManager->GetName() : TEXT("NULL-MassProcessingPhaseManager")) + TEXT("[ProcessingPhaseTick]");
}

FName FMassProcessingPhase::DiagnosticContext(bool bDetailed)
{
	return TEXT("MassProcessingPhase");
}

void FMassProcessingPhase::Initialize(FMassProcessingPhaseManager& InPhaseManager, const EMassProcessingPhase InPhase
	, const ETickingGroup InTickGroup)
{
	PhaseManager = &InPhaseManager;
	Phase = InPhase;
	TickGroup = InTickGroup;
}

//----------------------------------------------------------------------//
// FMassProcessingPhaseManager
//----------------------------------------------------------------------//
FMassProcessingPhaseManager::FMassProcessingPhaseManager(EProcessorExecutionFlags InProcessorExecutionFlags)
	: ProcessorExecutionFlags(InProcessorExecutionFlags)
{
	// register the canonical phases up front (with no processors yet) so that phase handles and the
	// OnPhaseStart/OnPhaseEnd delegates are usable straight away - consumers commonly subscribe to phase
	// events before Initialize gets called
	Coordinator.RegisterPhases(UE::Mass::Private::BuildCanonicalPhaseDescriptors({}));
}

FMassProcessingPhaseManager::~FMassProcessingPhaseManager() = default;

void FMassProcessingPhaseManager::Initialize(UObject& InOwner, TConstArrayView<FMassProcessingPhaseConfig> InProcessingPhasesConfig, const FString& DependencyGraphFileName)
{
	UWorld* World = InOwner.GetWorld();

	Owner = &InOwner;

	ProcessorExecutionFlags = UE::Mass::Utils::DetermineProcessorExecutionFlags(World, ProcessorExecutionFlags);
	const uint8 SupportedTickTypes = UE::Mass::Utils::DetermineProcessorSupportedTickTypes(World);

	for (int32 PhaseAsInt = 0; PhaseAsInt < static_cast<int32>(EMassProcessingPhase::MAX); ++PhaseAsInt)
	{
		FMassProcessingPhase& ProcessingPhase = ProcessingPhases[PhaseAsInt];
		ProcessingPhase.Initialize(*this, static_cast<EMassProcessingPhase>(PhaseAsInt), UE::Mass::Private::PhaseToTickingGroup[PhaseAsInt]);
		ProcessingPhase.SupportedTickTypes = SupportedTickTypes;
	}

	Coordinator.Initialize(InOwner, UE::Mass::Private::BuildCanonicalPhaseDescriptors(InProcessingPhasesConfig), ProcessorExecutionFlags);
}

void FMassProcessingPhaseManager::Deinitialize()
{
	Coordinator.Deinitialize();
}

void FMassProcessingPhaseManager::ExecutePhaseFromTick(const FMassProcessingPhase& Phase, const float DeltaTime
	, const ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
#if OBJECT_TRACE_ENABLED
	if (const TSharedPtr<FMassEntityManager>& LocalEntityManager = Coordinator.GetEntityManager())
	{
		UE_TRACE_MASS_SET_RECORDING_TIME(FObjectTrace::GetWorldElapsedTime(LocalEntityManager->GetWorld()))
	}
#endif

	Coordinator.ExecutePhase(Coordinator.GetPhaseHandle(Phase.Phase), DeltaTime, MyCompletionGraphEvent, CurrentThread);
}

const FGraphEventRef& FMassProcessingPhaseManager::TriggerPhase(const EMassProcessingPhase Phase, const float DeltaTime
	, const FGraphEventRef& MyCompletionGraphEvent, ENamedThreads::Type CurrentThread)
{
	check(Phase != EMassProcessingPhase::MAX);

	const FMassProcessingPhase& ProcessingPhase = ProcessingPhases[static_cast<int32>(Phase)];
	// before Initialize binds the tick functions their Phase member is still MAX - TriggerPhase is a no-op
	// then. Between Initialize and Start it reaches the coordinator, whose disarmed ExecutePhase makes it a
	// no-op as well. Manual triggering counts as a LEVELTICK_All tick, and honors tick-type suppression the
	// same way the tick-function path does.
	if (ProcessingPhase.Phase != EMassProcessingPhase::MAX && ProcessingPhase.ShouldTick(LEVELTICK_All))
	{
		ExecutePhaseFromTick(ProcessingPhase, DeltaTime, CurrentThread, MyCompletionGraphEvent);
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
#if WITH_MASSENTITY_DEBUG
	FMassDebugger::RegisterProcessorDataProvider(TEXT("Phase-executed processors"), InEntityManager, [WeakThis = AsWeak()](TArray<const UMassProcessor*>& OutProcessors)
	{
		if (TSharedPtr<FMassProcessingPhaseManager> SharedThis = WeakThis.Pin())
		{
			for (const FMassProcessingPhase& Phase : SharedThis->ProcessingPhases)
			{
				// null once Deinitialize cleared the phase processors (or before Initialize created them)
				if (const UMassCompositeProcessor* PhaseProcessor = Phase.DebugGetPhaseProcessor())
				{
					OutProcessors.Add(PhaseProcessor);
					OutProcessors.Append(PhaseProcessor->GetChildProcessorsView());
				}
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

	Coordinator.SetEntityManager(InEntityManager);

	if (UWorld* World = InEntityManager->GetWorld())
	{
		EnableTickFunctions(*World);
	}
}

void FMassProcessingPhaseManager::EnableTickFunctions(const UWorld& World)
{
	check(Coordinator.GetEntityManager());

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
		if (Phase.DebugGetPhaseProcessor() && bIsGameWorld)
		{
			// not logging this in the editor mode since it messes up the game-recorded vislog display (with its progressively larger timestamp)
			FStringOutputDevice Ar;
			Phase.DebugGetPhaseProcessor()->DebugOutputDescription(Ar);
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
	Coordinator.ClearEntityManager();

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
	if (IsPaused() == false)
	{
		UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Log, TEXT("Scheduling Pause for next FrameEnd phase"));
	}

	Coordinator.Pause();
}

void FMassProcessingPhaseManager::Resume()
{
	if (IsPaused())
	{
		UE_MASS_DEBUG_LOG(Owner.Get(), LogMass, Log, TEXT("Scheduling Resume for next PrePhysics phase"));
	}

	Coordinator.Resume();
}

FString FMassProcessingPhaseManager::GetName() const
{
	return GetNameSafe(Owner.Get()) + TEXT("_MassProcessingPhaseManager");
}

void FMassProcessingPhaseManager::RegisterDynamicProcessor(UMassProcessor& Processor)
{
	if (ensureMsgf(Processor.GetProcessingPhase() != EMassProcessingPhase::MAX
		, TEXT("%hs, Misconfigured processor %s, marked as ProcessingPhase == MAX"), __FUNCTION__, *Processor.GetName()))
	{
		Coordinator.RegisterDynamicProcessor(Processor, Coordinator.GetPhaseHandle(Processor.GetProcessingPhase()));
	}
}

void FMassProcessingPhaseManager::UnregisterDynamicProcessor(UMassProcessor& Processor)
{
	if (ensureMsgf(Processor.GetProcessingPhase() != EMassProcessingPhase::MAX
		, TEXT("%hs, Misconfigured processor %s, marked as ProcessingPhase == MAX"), __FUNCTION__, *Processor.GetName()))
	{
		Coordinator.UnregisterDynamicProcessor(Processor, Coordinator.GetPhaseHandle(Processor.GetProcessingPhase()));
	}
}

void FMassProcessingPhaseManager::RefreshDynamicProcessorScheduling(UMassProcessor& Processor)
{
	if (ensureMsgf(Processor.GetProcessingPhase() != EMassProcessingPhase::MAX
		, TEXT("%hs, Misconfigured processor %s, marked as ProcessingPhase == MAX"), __FUNCTION__, *Processor.GetName()))
	{
		Coordinator.RefreshDynamicProcessorScheduling(Processor, Coordinator.GetPhaseHandle(Processor.GetProcessingPhase()));
	}
}
