// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionEngine.h"
#include "Engine/World.h"
#include "ExecutionPhase.h"
#include "VerseExecution.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ExecutionEngine)

FWorldExecutionPhase::FWorldExecutionPhase()
{
	bCanEverTick = true;
	bStartWithTickEnabled = false;
}

void FWorldExecutionPhase::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread,	const FGraphEventRef& MyCompletionGraphEvent)
{
	ExecuteDelegate(DeltaTime);
}

void FWorldExecutionPhase::ExecuteDelegate(float DeltaTime)
{
	if (ExecutionPhase)
	{
		ExecutionPhase->Continue(DeltaTime);
	}
}

FString FWorldExecutionPhase::DiagnosticMessage()
{
	return PhaseName;
}

FName FWorldExecutionPhase::DiagnosticContext(bool bDetailed)
{
	return FName(*PhaseName);
}

void FWorldExecutionPhase::Initialize(ULevel* Level, ETickingGroup InTickGroup, const FString& InPhaseName, FExecutionPhase* ChainAfterPhase, const FString& ExecutionPhaseName /*= FString()*/)
{
	TickGroup = InTickGroup;
	PhaseName = InPhaseName;
	RegisterTickFunction(Level);
	SetTickFunctionEnable(true);

	const FName GraphPhaseName(ExecutionPhaseName.IsEmpty() ? PhaseName : ExecutionPhaseName);
	if (ChainAfterPhase)
	{
		FExecutionPhaseDependencies Deps;
		Deps.RunAfterPhases.Add(ChainAfterPhase);
		ExecutionPhase = FContinuableExecutionPhase::Create(GraphPhaseName, Deps, false);
	}
	else
	{
		// The chain head owns the graph entry and must be stand alone:
		// worlds ticked outside of (or multiple times per) BeginFrame/EndFrame re-enter the completed graph from the top.
		ExecutionPhase = FStandAloneExecutionPhase::Create(GraphPhaseName, false);
	}
}

void FWorldExecutionPhase::InitializeStandAlone(const FString& InPhaseName)
{
	PhaseName = InPhaseName;
	ExecutionPhase = FStandAloneExecutionPhase::Create(FName(PhaseName), false);
}

void FWorldExecutionPhase::Deinitialize(FExecutionManager* Manager)
{
	if (IsTickFunctionRegistered())
	{
		UnRegisterTickFunction();
	}

	if (ExecutionPhase)
	{
		FExecutionPhase::Destroy(ExecutionPhase, Manager);
	}
}

UWorldExecutionSubsystem::~UWorldExecutionSubsystem()
{
}

bool UWorldExecutionSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// replace with !EWorldType::None
	return Super::DoesSupportWorldType(WorldType) || WorldType == EWorldType::Inactive || WorldType == EWorldType::EditorPreview || WorldType == EWorldType::GamePreview || WorldType == EWorldType::GameRPC;
}


void UWorldExecutionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	ExecutionSystem = UExecutionSubsystem::Get();

	TNotNull<const UWorld*> World = &GetWorldRef();
	const FString WorldName = World->GetName();
	ULevel* Level = World->PersistentLevel;

	// The world phases are continuable: their entry node is the continuation the ticks/delegates resume.
	// The PrePhysics tick runs the Gameplay window, created under its own graph phase name.
	PrePhysics.Initialize(Level, TG_PrePhysics, TEXT("PrePhysicsPhase_") + WorldName, nullptr, TEXT("PrePhysicsGameplayPhase_") + WorldName);

	// Window at the end of the PrePhysics tick, after the stand-alone TransformComputation graph ran:
	// consumers of the finalized transforms (e.g. the rigid body push) run here, right before the physics simulation.
	FExecutionPhaseDependencies TransformUpdatedDeps;
	TransformUpdatedDeps.RunAfterPhases.Add(PrePhysics.ExecutionPhase);
	PrePhysicsTransformUpdated = FExecutionPhase::Create(FName(TEXT("PrePhysicsTransformUpdatedPhase_") + WorldName), TransformUpdatedDeps, false);

	StartPhysics.Initialize(Level, TG_StartPhysics, TEXT("StartPhysicsPhase_") + WorldName, PrePhysicsTransformUpdated);
	DuringPhysics.Initialize(Level, TG_DuringPhysics, TEXT("DuringPhysicsPhase_") + WorldName, StartPhysics.ExecutionPhase);
	EndPhysics.Initialize(Level, TG_EndPhysics, TEXT("EndPhysicsPhase_") + WorldName, DuringPhysics.ExecutionPhase);
	PostPhysics.Initialize(Level, TG_PostPhysics, TEXT("PostPhysicsPhase_") + WorldName, EndPhysics.ExecutionPhase);
	// The EndFrame update can be triggered at any time in the frame (e.g. worlds ticked outside of BeginFrame/EndFrame): its stand alone graph can be entered at any time.
	EndFrame.InitializeStandAlone(TEXT("EndFrame") + WorldName);

	// Stand-alone graph computing the transform hierarchy; only signal dependencies may cross into it.
	// Scheduled twice a frame: between the Gameplay and TransformUpdated windows (consumers read the finalized transforms right before the sim),
	// and at the entry of the EndFrame window (late anim signals propagate before render consumption).
	TransformComputation = FStandAloneExecutionPhase::Create(FName(TEXT("TransformComputationPhase_") + WorldName), false);
	TransformComputation->ScheduleBetween(*PrePhysics.ExecutionPhase, *PrePhysicsTransformUpdated);
	TransformComputation->ScheduleAtEntryOf(*EndFrame.ExecutionPhase);

	// @todo-ec: This is a system wide delegate but we register it 'per-world', update this once
	// we settle on whether the world ticks are integrated in the same graph or not
	// Currently this uses OnWorldTickEnd which runs on both the client and the server
	// Editor builds can update shaders very late in the frame so we need to run the EndFrame check after that in all situations
	// But dedicated servers never call OnWorldPreSendAllEndOfFrameUpdates and need to use OnWorldTickEnd
	if (World->GetNetMode() == NM_DedicatedServer)
	{
		EndFrame.DelegateHandle = FWorldDelegates::OnWorldTickEnd.AddLambda([this](UWorld* InWorld, ELevelTick InTickType, float InDeltaSeconds)
		{
			if (InWorld == GetWorld())
			{
				EndFrame.ExecuteDelegate(InDeltaSeconds);
			}
		});
	}
	else
	{
		EndFrame.DelegateHandle = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddLambda([this](UWorld* InWorld)
		{
			if (InWorld == GetWorld())
			{
				EndFrame.ExecuteDelegate(InWorld->GetDeltaSeconds());
			}
		});
	}
	
	TickEvents = NewObject<verse::tick_events>();
	TickEvents->Init(this);
}

void UWorldExecutionSubsystem::Deinitialize()
{
	// Try removing from both as the net mode may not be correct at this point
	if (!FWorldDelegates::OnWorldTickEnd.Remove(EndFrame.DelegateHandle))
	{
		FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(EndFrame.DelegateHandle);
	}

	FExecutionManager* Manager = &ExecutionSystem->GetManager();

	// TransformComputation first: its links (registered into the other graphs) are unregistered with it.
	FExecutionPhase::Destroy(TransformComputation, Manager);
	PrePhysics.Deinitialize(Manager);
	FExecutionPhase::Destroy(PrePhysicsTransformUpdated, Manager);
	StartPhysics.Deinitialize(Manager);
	DuringPhysics.Deinitialize(Manager);
	EndPhysics.Deinitialize(Manager);
	PostPhysics.Deinitialize(Manager);
	EndFrame.Deinitialize(Manager);

	ExecutionSystem = nullptr;
	TickEvents->DeInit();
	TickEvents = nullptr;
}

void UWorldExecutionSubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UWorldExecutionSubsystem* ExecutionSubsystem = (UWorldExecutionSubsystem*)InThis;
	check(ExecutionSubsystem);

	Collector.AddReferencedObject(ExecutionSubsystem->TickEvents, ExecutionSubsystem);
}

IExecutionRegistrar& UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(const UWorld* World)
{
	const UWorldExecutionSubsystem* Subsystem = World ? World->GetSubsystem<UWorldExecutionSubsystem>() : nullptr;
	if (FExecutionPhase* Phase = Subsystem ? Subsystem->GetPrePhysicsTransformUpdated() : nullptr)
	{
		return *Phase;
	}
	return FExecutionManager::Get();
}

IExecutionRegistrar& UWorldExecutionSubsystem::GetTransformComputationOrGlobal(const UWorld* World)
{
	const UWorldExecutionSubsystem* Subsystem = World ? World->GetSubsystem<UWorldExecutionSubsystem>() : nullptr;
	if (FExecutionPhase* Phase = Subsystem ? Subsystem->GetTransformComputation() : nullptr)
	{
		return *Phase;
	}
	return FExecutionManager::Get();
}

IExecutionRegistrar& UWorldExecutionSubsystem::GetEndFrameOrGlobal(const UWorld* World)
{
	const UWorldExecutionSubsystem* Subsystem = World ? World->GetSubsystem<UWorldExecutionSubsystem>() : nullptr;
	if (FExecutionPhase* Phase = Subsystem ? Subsystem->GetEndFrame() : nullptr)
	{
		return *Phase;
	}
	return FExecutionManager::Get();
}
