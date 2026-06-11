// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionEngine.h"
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
	// This defensive setup will be removed once we decide what to do with Worlds being manually ticked outside of BeginFrame/EndFrame. 
	FExecutionManager& ExecutionManager = FExecutionManager::Get();
	if (ExecutionManager.CanBeContinued(ContinuationConnector))
	{
		ExecutionManager.Continue(ContinuationConnector, DeltaTime);
	}
	else
	{
		checkf(ExecutionManager.ContinuationIsEmpty(ContinuationConnector), TEXT("Expecting an execution phase empty of updates. Execution phase can't be continued due to the ExecutionGraph being in an invalid state, and also can't be skipped over since it's not empty of updates to run."));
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

	PrePhysics.ExecutionPhase = FExecutionPhase::Create(FName("PrePhysics"), FExecutionPhaseDependencies(), false);
	StartPhysics.ExecutionPhase = FExecutionPhase::Create(FName("StartPhysics"), FExecutionPhaseDependencies(), false);
	DuringPhysics.ExecutionPhase = FExecutionPhase::Create(FName("DuringPhysics"), FExecutionPhaseDependencies(), false);
	EndPhysics.ExecutionPhase = FExecutionPhase::Create(FName("EndPhysics"), FExecutionPhaseDependencies(), false);
	PostPhysics.ExecutionPhase = FExecutionPhase::Create(FName("PostPhysics"), FExecutionPhaseDependencies(), false);
	EndFrame.ExecutionPhase = FExecutionPhase::Create(FName("EndFrame"), FExecutionPhaseDependencies(), false);

	const FString WorldName = *GetWorld()->GetName();
	PrePhysics.ContinuationConnector = UExecutionSubsystem::Get()->GetManager().RegisterContinuation(FName(FString::Printf(TEXT("PrePhysics_%s"), *WorldName)), FUpdateDependencies{ {PrePhysics.ExecutionPhase->GetBegin()} });
	StartPhysics.ContinuationConnector = UExecutionSubsystem::Get()->GetManager().RegisterContinuation(FName(FString::Printf(TEXT("PreToStartPhysics_%s"), *WorldName)), FUpdateDependencies{ {StartPhysics.ExecutionPhase->GetBegin()}, {PrePhysics.ExecutionPhase->GetEnd()}});
	DuringPhysics.ContinuationConnector = UExecutionSubsystem::Get()->GetManager().RegisterContinuation(FName(FString::Printf(TEXT("StartToDuringPhysics%s"), *WorldName)), FUpdateDependencies{ {DuringPhysics.ExecutionPhase->GetBegin()}, {StartPhysics.ExecutionPhase->GetEnd()} });
	EndPhysics.ContinuationConnector = UExecutionSubsystem::Get()->GetManager().RegisterContinuation(FName(FString::Printf(TEXT("DuringToEndPhysics%s"), *WorldName)), FUpdateDependencies{ {EndPhysics.ExecutionPhase->GetBegin()}, {DuringPhysics.ExecutionPhase->GetEnd()} });
	PostPhysics.ContinuationConnector = UExecutionSubsystem::Get()->GetManager().RegisterContinuation(FName(FString::Printf(TEXT("EndToPostPhysics%s"), *WorldName)), FUpdateDependencies{ {PostPhysics.ExecutionPhase->GetBegin()}, {EndPhysics.ExecutionPhase->GetEnd()} });
	EndFrame.ContinuationConnector = UExecutionSubsystem::Get()->GetManager().RegisterContinuation(FName(FString::Printf(TEXT("EndFrame%s"), *WorldName)), FUpdateDependencies{ {EndFrame.ExecutionPhase->GetBegin()}, {} });

	TNotNull<const UWorld*> World = &GetWorldRef();
	PrePhysics.TickGroup = TG_PrePhysics;
	PrePhysics.PhaseName = TEXT("PrePhysicsPhase");
	PrePhysics.RegisterTickFunction(World->PersistentLevel);
	PrePhysics.SetTickFunctionEnable(true);
	StartPhysics.TickGroup = TG_StartPhysics;
	StartPhysics.PhaseName = TEXT("StartPhysicsPhase");
	StartPhysics.RegisterTickFunction(World->PersistentLevel);
	StartPhysics.SetTickFunctionEnable(true);
	DuringPhysics.TickGroup = TG_DuringPhysics;
	DuringPhysics.PhaseName = TEXT("DuringPhysicsPhase");
	DuringPhysics.RegisterTickFunction(World->PersistentLevel);
	DuringPhysics.SetTickFunctionEnable(true);
	EndPhysics.TickGroup = TG_EndPhysics;
	EndPhysics.PhaseName = TEXT("EndPhysicsPhase");
	EndPhysics.RegisterTickFunction(World->PersistentLevel);
	EndPhysics.SetTickFunctionEnable(true);
	PostPhysics.TickGroup = TG_PostPhysics;
	PostPhysics.PhaseName = TEXT("PostPhysicsPhase");
	PostPhysics.RegisterTickFunction(World->PersistentLevel);
	PostPhysics.SetTickFunctionEnable(true);

	// @todo-ec: This is a system wide delegate but we register it 'per-world', update this once
	// we settle on whether the world ticks are integrated in the same graph or not 
	// Currently this uses OnWorldTickEnd which runs on both the client and the server
	EndFrame.PhaseName = TEXT("EndFrame");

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
	PrePhysics.UnRegisterTickFunction();
	StartPhysics.UnRegisterTickFunction();
	DuringPhysics.UnRegisterTickFunction();
	EndPhysics.UnRegisterTickFunction();
	PostPhysics.UnRegisterTickFunction();

	// Try removing from both as the net mode may not be correct at this point
	if (!FWorldDelegates::OnWorldTickEnd.Remove(EndFrame.DelegateHandle))
	{
		FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(EndFrame.DelegateHandle);
	}

	FExecutionManager* Manager = &ExecutionSystem->GetManager();
	
	FExecutionPhase::Destroy(PrePhysics.ExecutionPhase, Manager);
	FExecutionPhase::Destroy(StartPhysics.ExecutionPhase, Manager);
	FExecutionPhase::Destroy(DuringPhysics.ExecutionPhase, Manager);
	FExecutionPhase::Destroy(EndPhysics.ExecutionPhase, Manager);
	FExecutionPhase::Destroy(PostPhysics.ExecutionPhase, Manager);
	FExecutionPhase::Destroy(EndFrame.ExecutionPhase, Manager);

	Manager->Unregister(PrePhysics.ContinuationConnector);
	Manager->Unregister(StartPhysics.ContinuationConnector);
	Manager->Unregister(DuringPhysics.ContinuationConnector);
	Manager->Unregister(EndPhysics.ContinuationConnector);
	Manager->Unregister(PostPhysics.ContinuationConnector);
	Manager->Unregister(EndFrame.ContinuationConnector);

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
