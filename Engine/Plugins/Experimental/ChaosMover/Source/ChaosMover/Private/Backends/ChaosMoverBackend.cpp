// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/Backends/ChaosMoverBackend.h"

#include "Backends/ChaosMoverSubsystem.h"
#include "NetworkChaosMoverData.h"

#include "ChaosMover/ChaosMoverSimulation.h"
#include "Components/PrimitiveComponent.h"
#include "Framework/Threading.h"
#include "GameFramework/Pawn.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "MovementModeStateMachine.h"
#include "MoveLibrary/MovementMixer.h"
#include "MoveLibrary/MoverBlackboard.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosMoverBackend)

UChaosMoverBackendComponent::UChaosMoverBackendComponent()
{
	PrimaryComponentTick.bCanEverTick = false;

	bWantsInitializeComponent = true;
	bAutoActivate = true;

	if (const Chaos::FPhysicsSolver* Solver = GetPhysicsSolver())
	{
		bIsUsingAsyncPhysics = Solver->IsUsingAsyncResults();
	}

	if (Chaos::FPhysicsSolverBase::IsNetworkPhysicsPredictionEnabled())
	{
		SetIsReplicatedByDefault(true);
	}
}

void UChaosMoverBackendComponent::InitializeComponent()
{
	Super::InitializeComponent();

	// Create NetworkPhysicsComponent
	if (Chaos::FPhysicsSolverBase::IsNetworkPhysicsPredictionEnabled() && bIsUsingAsyncPhysics)
	{
		NetworkPhysicsComponent = NewObject<UNetworkPhysicsComponent>(GetOwner(), TEXT("PhysMover_NetworkPhysicsComponent"));

		// This isn't technically a DSO component, but set it net addressable as though it is
		NetworkPhysicsComponent->SetNetAddressable();
		NetworkPhysicsComponent->SetIsReplicated(true);
		NetworkPhysicsComponent->RegisterComponent();
		if (!NetworkPhysicsComponent->HasBeenInitialized())
		{
			NetworkPhysicsComponent->InitializeComponent();
		}
		NetworkPhysicsComponent->Activate(true);

		// Register network data for recording and rewind/resim
		NetworkPhysicsComponent->CreateDataHistory<UE::ChaosMover::FNetworkDataTraits>(this);

		if (NetworkPhysicsComponent->HasServerWorld())
		{
			if (APawn* PawnOwner = Cast<APawn>(GetOwner()))
			{
				// When we're owned by a pawn, keep an eye on whether it's currently player-controlled or not
				PawnOwner->ReceiveControllerChangedDelegate.AddUniqueDynamic(this, &ThisClass::HandleOwningPawnControllerChanged_Server);
				HandleOwningPawnControllerChanged_Server(PawnOwner, nullptr, PawnOwner->Controller);
			}
			else
			{
				// If the owner isn't a pawn, there's no chance of player input happening, so inputs to the PT are always produced on the server
				NetworkPhysicsComponent->SetIsRelayingLocalInputs(true);
			}
		}

		bIsInputProducer = NetworkPhysicsComponent->IsLocallyControlled();
	}

	MoverBlackboard_Async = NewObject<UMoverBlackboard>(GetOwner(), TEXT("MoverBlackboard_Async"));
	MovementMixer_Async = NewObject<UMovementMixer>(GetOwner(), TEXT("MovementMixer_Async"));
}

void UChaosMoverBackendComponent::UninitializeComponent()
{
	if (NetworkPhysicsComponent)
	{
		NetworkPhysicsComponent->RemoveDataHistory();
		NetworkPhysicsComponent->DestroyComponent();
		NetworkPhysicsComponent = nullptr;
	}

	if (MoverBlackboard_Async)
	{
		MoverBlackboard_Async = nullptr;
	}

	if (MovementMixer_Async)
	{
		MovementMixer_Async = nullptr;
	}

	Super::UninitializeComponent();
}

void UChaosMoverBackendComponent::HandleOwningPawnControllerChanged_Server(APawn* OwnerPawn, AController* OldController, AController* NewController)
{
	// Inputs for player-controlled pawns originate on the player's client, all others originate on the server
	if (NetworkPhysicsComponent)
	{
		NetworkPhysicsComponent->SetIsRelayingLocalInputs(!OwnerPawn->IsPlayerControlled());
		bIsInputProducer = NetworkPhysicsComponent->IsLocallyControlled();
	}
}

void UChaosMoverBackendComponent::HandleUpdatedComponentPhysicsStateChanged(UPrimitiveComponent* ChangedComponent, EComponentPhysicsStateChange StateChange)
{
	if (StateChange == EComponentPhysicsStateChange::Destroyed)
	{
	}
	else if (StateChange == EComponentPhysicsStateChange::Created)
	{
	}

	InitSimulation();
}

Chaos::FPhysicsSolver* UChaosMoverBackendComponent::GetPhysicsSolver() const
{
	if (UWorld* World = GetWorld())
	{
		if (FPhysScene* Scene = World->GetPhysicsScene())
		{
			return Scene->GetSolver();
		}
	}
	return nullptr;
}

UMoverComponent& UChaosMoverBackendComponent::GetMoverComponent() const
{
	return *GetOuterUMoverComponent();
}

Chaos::FPBDRigidParticle* UChaosMoverBackendComponent::GetControlledParticle() const
{
	if (IPhysicsComponent* PhysicsComponent = Cast<IPhysicsComponent>(GetMoverComponent().GetUpdatedComponent()))
	{
		if (Chaos::FPhysicsObject* PhysObj = PhysicsComponent->GetPhysicsObjectByName(NAME_None))
		{
			return FPhysicsObjectExternalInterface::LockRead(PhysObj)->GetRigidParticle(PhysObj);
		}
	}

	return nullptr;
}

TSharedPtr<UE::ChaosMover::FSimulation> UChaosMoverBackendComponent::CreateSimulation()
{
	return MakeShared<UE::ChaosMover::FSimulation>();
}

void UChaosMoverBackendComponent::InitSimulation()
{
	SimOutputRecord.Clear();

	UE::ChaosMover::FSimulationOutputData OutputData;
	OutputData.SyncState.MovementMode = GetMoverComponent().StartingMovementMode;

	FMoverTimeStep TimeStep;
	if (Chaos::FPhysicsSolver* Solver = GetPhysicsSolver())
	{
		TimeStep.BaseSimTimeMs = Solver->GetPhysicsResultsTime_External() * 1000.0f;
		TimeStep.ServerFrame = Solver->GetCurrentFrame();
		TimeStep.StepMs = Solver->GetAsyncDeltaTime() * 1000.0f;
	}

	SimOutputRecord.Add(TimeStep, OutputData);

	Simulation->SimBlackboardWeakPtr = TWeakObjectPtr<UMoverBlackboard>(MoverBlackboard_Async);
	Simulation->MovementMixerWeakPtr =  TWeakObjectPtr<UMovementMixer>(MovementMixer_Async);

	InitSimulationStateMachine();

	Simulation->Init(OutputData.SyncState);
}

void UChaosMoverBackendComponent::InitSimulationStateMachine()
{
	if (!GetOwner())
	{
		return;
	}

	UMoverComponent& MoverComp = GetMoverComponent();

	// Set up FSM and initial movement states

	Simulation->MoverStateMachine.SetOwnerActorName(GetNameSafe(GetOwner()));
	Simulation->MoverStateMachine.SetOwnerActorLocalNetRole(GetOwner()->GetLocalRole());

	TObjectPtr<UImmediateMovementModeTransition> ImmediateMovementModeTransition = NewObject<UImmediateMovementModeTransition>(&MoverComp, TEXT("ImmediateMovementModeTransition"), RF_Transient);
	TObjectPtr<UNullMovementMode> NullMovementMode = NewObject<UNullMovementMode>(&MoverComp, TEXT("NullMovementMode"), RF_Transient);

	Simulation->MoverStateMachine.InitDefaultModesAndTransitions(ImmediateMovementModeTransition, NullMovementMode);

	Simulation->MoverStateMachine.ClearAllMovementModes();
	Simulation->MoverStateMachine.ClearAllGlobalTransitions();

	bool bHasMatchingStartingState = false;

	for (const TPair<FName, TObjectPtr<UBaseMovementMode>>& Element : MoverComp.MovementModes)
	{
		if (Element.Value.Get() == nullptr)
		{
			UE_LOG(LogMover, Warning, TEXT("Invalid Movement Mode type '%s' detected on %s. Mover actor will not function correctly."),
				*Element.Key.ToString(), *GetNameSafe(GetOwner()));
			continue;
		}

		Simulation->MoverStateMachine.RegisterMovementMode(Element.Key, Element.Value);

		bHasMatchingStartingState |= (MoverComp.StartingMovementMode == Element.Key);
	}

	for (TObjectPtr<UBaseMovementModeTransition>& Transition : MoverComp.Transitions)
	{
		Simulation->MoverStateMachine.RegisterGlobalTransition(Transition);
	}

	if (!bHasMatchingStartingState)
	{
		UE_LOG(LogMover, Warning, TEXT("Invalid StartingMovementMode '%s' specified on %s. Mover actor will not function."),
			*MoverComp.StartingMovementMode.ToString(), *GetNameSafe(GetOwner()));
	}
	else if (MoverComp.StartingMovementMode != NAME_None)
	{
		Simulation->MoverStateMachine.SetDefaultMode(MoverComp.StartingMovementMode);
		Simulation->MoverStateMachine.QueueNextMode(MoverComp.StartingMovementMode);
	}
}

void UChaosMoverBackendComponent::BeginPlay()
{
	Super::BeginPlay();

	Simulation = CreateSimulation();
	InitSimulation();

	// Register with the world subsystem
	if (UChaosMoverSubsystem* ChaosMoverSubsystem = UWorld::GetSubsystem<UChaosMoverSubsystem>(GetWorld()))
	{
		ChaosMoverSubsystem->Register(this);
	}

	// Register a callback to watch for component state changes
	if (UPrimitiveComponent* PrimComp = Cast<UPrimitiveComponent>(GetMoverComponent().GetUpdatedComponent()))
	{
		PrimComp->OnComponentPhysicsStateChanged.AddUniqueDynamic(this, &ThisClass::HandleUpdatedComponentPhysicsStateChanged);
	}
}

void UChaosMoverBackendComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Simulation.Reset();

	if (UPrimitiveComponent* PrimComp = Cast<UPrimitiveComponent>(GetMoverComponent().GetUpdatedComponent()))
	{
		PrimComp->OnComponentPhysicsStateChanged.RemoveDynamic(this, &ThisClass::HandleUpdatedComponentPhysicsStateChanged);
	}

	if (UChaosMoverSubsystem* ChaosMoverSubsystem = UWorld::GetSubsystem<UChaosMoverSubsystem>(GetWorld()))
	{
		ChaosMoverSubsystem->Unregister(this);
	}

	Super::EndPlay(EndPlayReason);
}

FMoverTimeStep UChaosMoverBackendComponent::GetMoverTimeStep(double DeltaTimeInSeconds, int32 NetworkPhysicsTickOffset) const
{
	FMoverTimeStep TimeStep;
	if (Chaos::FPhysicsSolver* Solver = GetPhysicsSolver())
	{
		TimeStep.ServerFrame = Solver->GetCurrentFrame() + NetworkPhysicsTickOffset;
		TimeStep.StepMs = DeltaTimeInSeconds * 1000.0f;
		TimeStep.BaseSimTimeMs = Solver->GetPhysicsResultsTime_External() * 1000.0f + NetworkPhysicsTickOffset * TimeStep.StepMs;
		TimeStep.bIsResimulating = false;
	}

	return TimeStep;
}

void UChaosMoverBackendComponent::ProduceInputData(int32 PhysicsStep, int32 NumSteps, double DeltaTimeInSeconds, int32 NetworkPhysicsTickOffset, UE::ChaosMover::FSimulationInputData& InputData)
{
	Chaos::EnsureIsInGameThreadContext();

	FMoverTimeStep TimeStep = GetMoverTimeStep(DeltaTimeInSeconds, NetworkPhysicsTickOffset);

	if (bIsInputProducer)
	{
		GenerateInput(TimeStep, InputData);
	}

	// Cache the produced input on the simulation so that it can be written to the network data
	// This happens before the async input is received
	Simulation->InitNetInputData(InputData.InputCmd);

	UMoverComponent& MoverComp = GetMoverComponent();

	// Add default simulation input data
	FChaosMoverSimulationDefaultInputs& SimInputs = InputData.InputParams.FindOrAddMutableDataByType<FChaosMoverSimulationDefaultInputs>();
	SimInputs.Gravity = MoverComp.GetGravityAcceleration();
	SimInputs.UpDir = MoverComp.GetUpDirection();
	SimInputs.OwningActor = GetOwner();
	if (UPrimitiveComponent* PrimComp = Cast<UPrimitiveComponent>(MoverComp.GetUpdatedComponent()))
	{
		PrimComp->InitSweepCollisionParams(SimInputs.CollisionQueryParams, SimInputs.CollisionResponseParams);
		SimInputs.CollisionChannel = PrimComp->GetCollisionObjectType();
		PrimComp->CalcBoundingCylinder(SimInputs.BoundingCylinderRadius, SimInputs.BoundingCylinderfHeight);
	}
	if (IPhysicsComponent* PhysComp = Cast<IPhysicsComponent>(MoverComp.GetUpdatedComponent()))
	{
		SimInputs.PhysicsObject = PhysComp->GetPhysicsObjectById(0); // Get the root physics object
	}

	if (MoverComp.OnPreSimulationTick.IsBound())
	{
		MoverComp.OnPreSimulationTick.Broadcast(TimeStep, InputData.InputCmd);
	}
}

void UChaosMoverBackendComponent::GenerateInput(const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData)
{
	UMoverComponent& MoverComp = GetMoverComponent();
	MoverComp.ProduceInput(TimeStep.StepMs, &InputData.InputCmd);
}

void UChaosMoverBackendComponent::ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData)
{
	Chaos::EnsureIsInGameThreadContext();

	SimOutputRecord.Add(TimeStep, OutputData);
}

void UChaosMoverBackendComponent::FinalizeFrame(double ResultsTimeInSeconds)
{
	Chaos::EnsureIsInGameThreadContext();

	FMoverTimeStep TimeStep;
	UE::ChaosMover::FSimulationOutputData InterpolatedOutput;
	if (bIsUsingAsyncPhysics)
	{
		SimOutputRecord.GetInterpolated(ResultsTimeInSeconds, TimeStep, InterpolatedOutput);
	}
	else
	{
		InterpolatedOutput = SimOutputRecord.GetLatest();
	}

	// Physics interactions in the last frame may have caused a change in position or velocity that's different from what a simple lerp would predict,
	// so stomp the lerped sync state's transform data with that of the actual particle after the last sim frame
	FMoverDefaultSyncState& TransformSyncState = InterpolatedOutput.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	if (Chaos::FPBDRigidParticle* Particle = GetControlledParticle())
	{
		TransformSyncState.SetTransforms_WorldSpace(Particle->GetX(), FRotator(Particle->GetR()), Particle->GetV(), TransformSyncState.GetMovementBase(), TransformSyncState.GetMovementBaseBoneName());

		// Make sure the move direction intent is in base space (the base quat is identity if there's no base, effectively making this a no-op)
		TransformSyncState.MoveDirectionIntent = TransformSyncState.GetCapturedMovementBaseQuat().UnrotateVector(TransformSyncState.MoveDirectionIntent);
	}

	// This eventually will process any events queued by the simulation during the async tick.
	// For now it's just movement mode activation, deactivation and transition callbacks.
	FlushModeChangeEvents();

	UMoverComponent& MoverComp = GetMoverComponent();
	MoverComp.SetSimulationOutput(TimeStep, InterpolatedOutput);
	MoverComp.OnPostSimulationTick.Broadcast(TimeStep);
}

void UChaosMoverBackendComponent::ApplyNetInputData(const FMoverInputCmdContext& InNetInputCmd)
{
	if (Simulation)
	{
		Simulation->ApplyNetInputData(InNetInputCmd);
	}
}

void UChaosMoverBackendComponent::BuildNetInputData(FMoverInputCmdContext& OutNetInputCmd) const
{
	if (Simulation)
	{
		Simulation->BuildNetInputData(OutNetInputCmd);
	}
}

void UChaosMoverBackendComponent::ApplyNetStateData(const FMoverSyncState& InNetSyncState)
{
	if (Simulation)
	{
		Simulation->ApplyNetStateData(InNetSyncState);
	}
}

void UChaosMoverBackendComponent::BuildNetStateData(FMoverSyncState& OutNetSyncState) const
{
	if (Simulation)
	{
		Simulation->BuildNetStateData(OutNetSyncState);
	}
}

void UChaosMoverBackendComponent::RegisterSimulation() const
{
	if (UChaosMoverSubsystem* ChaosMoverSubsystem = UWorld::GetSubsystem<UChaosMoverSubsystem>(GetWorld()))
	{
		ChaosMoverSubsystem->RegisterSimulation(Simulation);
	}
}

/** Flushes the queue of mode changed events, which causes all movement mode change callbacks to be called
* This is not async safe, should only be called on the gameplay thread
*/
void UChaosMoverBackendComponent::FlushModeChangeEvents()
{
	if (Simulation)
	{
		const TArray<UE::ChaosMover::FMovementModeChangeEvent>& QueuedModeChangeEvents = Simulation->MoverStateMachine.GetQueuedModeChangeEvents();
		UMoverComponent& MoverComp = GetMoverComponent();

		for (int i = QueuedModeChangeEvents.Num() - 1; i >= 0; --i)
		{
			const UE::ChaosMover::FMovementModeChangeEvent& MovementModeChangeEvent = QueuedModeChangeEvents[i];
			TStrongObjectPtr<UBaseMovementMode> PreviousMovementMode = MovementModeChangeEvent.PreviousMovementMode.Pin();
			TStrongObjectPtr<UBaseMovementMode> NextMovementMode = MovementModeChangeEvent.NextMovementMode.Pin();

			if (PreviousMovementMode)
			{
				PreviousMovementMode->Deactivate();
			}

			if (NextMovementMode)
			{
				NextMovementMode->Activate();
			}

			// Signal movement mode change event
			MoverComp.OnMovementModeChanged.Broadcast(MovementModeChangeEvent.PreviousMovementModeName, MovementModeChangeEvent.NextMovementModeName);
		}

		Simulation->MoverStateMachine.ClearQueuedModeChangeEvents();
	}
}

