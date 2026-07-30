// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverTestBackendLiaison.h"
#include "MoverTestObject.h"
#include "MoverTestTypes.h"
#include "MoverSimulationTypes.h"
#include "MoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverTestBackendLiaison)

void UMoverTestBackendLiaison::Initialize(IMoverObjectInterface* InMoverObject)
{
	Uninitialize();

	if (!InMoverObject)
	{
		return;
	}

	MoverObjectObj = Cast<UObject>(InMoverObject);
	MoverObjectInterface = InMoverObject;

	// Start the simulation clock at frame 0, t=0. Tick advances it from here.
	CurrentTimeStep = FMoverTimeStep();
	CurrentTimeStep.ServerFrame = 0;
	CurrentTimeStep.BaseSimTimeMs = 0.0;

	// Create and initialise the simulation, borrowing the mover object's
	// registered movement modes and initial transform.
	Simulation = NewObject<UMoverTestObjectSimulation>(this, TEXT("Simulation"));

	if (UMoverTestObject* TestObj = Cast<UMoverTestObject>(InMoverObject))
	{
		UMoverTestObjectSimulation::FInitParams Params;
		Params.World = TestObj->GetWorld();
		Params.InitialLocation = TestObj->GetMoverLocation();
		Params.InitialRotation = TestObj->GetMoverRotation();
		Params.InitialVelocity = TestObj->GetMoverVelocity();
		Params.ModesToRegister = TestObj->MovementModes;
		Params.StartingMovementMode = MoveForwardModeName;
		Simulation->Init(Params);
	}

	// Give the mover object a back-reference to the simulation so QueueNextMode works
	if (MoverObjectInterface)
	{
		MoverObjectInterface->SetMoverSimulation(*Simulation);
	}
}

void UMoverTestBackendLiaison::Tick(float InDeltaTime)
{
	if (!Simulation || !MoverObjectInterface || !MoverObjectObj)
	{
		return;
	}

	// Seed the sync state from the mover object's current transform (the
	// test can set this via IMoverObjectInterface before calling Tick).
	FMoverSyncState SyncState;
	FMoverAuxStateContext AuxState;
	Simulation->InitializeSimulationState(SyncState, AuxState);

	FMoverDefaultSyncState& DefaultSync = SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	DefaultSync.SetTransforms_WorldSpace(
		MoverObjectInterface->GetMoverLocation(),
		MoverObjectInterface->GetMoverRotation(),
		MoverObjectInterface->GetMoverVelocity(),
		FVector::ZeroVector);

	// Build tick start data.
	FMoverTickStartData StartData;
	StartData.SyncState = SyncState;
	StartData.AuxState = AuxState;

	// Let the mover object produce its own input via IMoverInputProducerInterface.
	if (IMoverInputProducerInterface* InputProducer = Cast<IMoverInputProducerInterface>(MoverObjectObj))
	{
		InputProducer->ProduceInput_Implementation(static_cast<int32>(InDeltaTime * 1000.0f), StartData.InputCmd);
	}

	CurrentTimeStep.StepMs = InDeltaTime * 1000.0f;

	FMoverTickEndData EndData;
	EndData.InitForNewFrame();

	// Run the simulation tick.
	Simulation->DoSimulationTick(CurrentTimeStep, StartData, EndData);

	// Forward the results back to the mover object
	if (MoverObjectInterface)
	{
		MoverObjectInterface->OnStateUpdated(EndData.SyncState, EndData.AuxState);

		// Update the test object's transform from the output sync state so that
		// the next tick's seed reads the correct accumulated state.
		if (const FMoverDefaultSyncState* OutputSync = EndData.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
		{
			if (UMoverTestObject* TestObj = Cast<UMoverTestObject>(MoverObjectObj))
			{
				TestObj->SetLocation(OutputSync->GetLocation_WorldSpace());
				TestObj->SetRotation(OutputSync->GetOrientation_WorldSpace());
				TestObj->SetVelocity(OutputSync->GetVelocity_WorldSpace());
			}
		}
	}

	// BaseSimTimeMs is the time at the START of a step, so it only advances once the step is complete.
	++CurrentTimeStep.ServerFrame;
	CurrentTimeStep.BaseSimTimeMs += CurrentTimeStep.StepMs;
}

void UMoverTestBackendLiaison::Uninitialize()
{
	if (Simulation)
	{
		Simulation->Uninit();
		Simulation = nullptr;
	}

	MoverObjectObj = nullptr;
	MoverObjectInterface = nullptr;
	CurrentTimeStep = FMoverTimeStep();
}

IMoverObjectInterface* UMoverTestBackendLiaison::GetMoverObject() const
{
	return MoverObjectInterface;
}
