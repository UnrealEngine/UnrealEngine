// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMoverSubsystem.h"

#include "ChaosMoverAsyncCallback.h"

#include "ChaosMover/Backends/ChaosMoverBackend.h"
#include "ChaosMover/ChaosMoverDeveloperSettings.h"
#include "GameFramework/PlayerController.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/NetworkPhysicsComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosMoverSubsystem)

bool UChaosMoverSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UChaosMoverSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	if (FPhysScene* PhysScene = InWorld.GetPhysicsScene())
	{
		PhysScenePostTickCallbackHandle = PhysScene->OnPhysScenePostTick.AddUObject(this, &UChaosMoverSubsystem::OnPostPhysicsTick);

		if (Chaos::FPhysicsSolver* Solver = PhysScene->GetSolver())
		{
			AsyncCallback = Solver->CreateAndRegisterSimCallbackObject_External<UE::ChaosMover::FAsyncCallback>();
			AsyncCallback->PhysicsSolver = Solver;

			if (FNetworkPhysicsCallback* SolverCallback = static_cast<FNetworkPhysicsCallback*>(Solver->GetRewindCallback()))
			{
				InjectInputsExternalCallbackHandle = SolverCallback->InjectInputsExternal.AddUObject(this, &UChaosMoverSubsystem::InjectInputs_External);
			}
		}
	}
}

void UChaosMoverSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		if (FPhysScene* PhysScene = World->GetPhysicsScene())
		{
			if (Chaos::FPhysicsSolver* Solver = PhysScene->GetSolver())
			{
				if (InjectInputsExternalCallbackHandle.IsValid())
				{
					if (FNetworkPhysicsCallback* SolverCallback = static_cast<FNetworkPhysicsCallback*>(Solver->GetRewindCallback()))
					{
						SolverCallback->InjectInputsExternal.Remove(InjectInputsExternalCallbackHandle);
					}
				}

				if (PhysScenePostTickCallbackHandle.IsValid())
				{
					PhysScene->OnPhysScenePostTick.Remove(PhysScenePostTickCallbackHandle);
				}

				if (AsyncCallback)
				{
					Solver->UnregisterAndFreeSimCallbackObject_External(AsyncCallback);
				}
			}
		}
	}

	Super::Deinitialize();
}

void UChaosMoverSubsystem::Register(TWeakObjectPtr<UChaosMoverBackendComponent> InBackend)
{
	Backends.AddUnique(InBackend);
	bBackendsListDirty = true;
}

void UChaosMoverSubsystem::Unregister(TWeakObjectPtr<UChaosMoverBackendComponent> InBackend)
{
	Backends.Remove(InBackend);
	bBackendsListDirty = true;
}

void UChaosMoverSubsystem::RegisterSimulation(TSharedPtr<UE::ChaosMover::FSimulation> Simulation)
{
	AsyncCallback->Simulations.Add(Simulation);
}

void UChaosMoverSubsystem::UnregisterAllSimulations()
{
	AsyncCallback->Simulations.Empty();
}

void UChaosMoverSubsystem::InjectInputs_External(int32 PhysicsStep, int32 NumSteps)
{
	if (!AsyncCallback)
	{
		return;
	}

	// Clear invalid data before we attempt to use it.
	bBackendsListDirty |= Backends.RemoveAllSwap([](const TWeakObjectPtr<UChaosMoverBackendComponent> Backend) {
		return (Backend.IsValid() == false);
		}) > 0;

	// Copy a list of active backends to the callback
	if (bBackendsListDirty)
	{
		AsyncCallback->Backends.Empty();
		for (int Idx = 0; Idx < Backends.Num(); ++Idx)
		{
			Backends[Idx]->RegisterSimulation();
			AsyncCallback->Backends.Add(Backends[Idx]);
		}
		bBackendsListDirty = false;
	}

	// Refresh the network physics tick offset in the async callback
	const int32 NetPhysicsTickOffset = GetNetworkPhysicsTickOffset();
	AsyncCallback->NetworkPhysicsTickOffset = NetPhysicsTickOffset;

	UE::ChaosMover::FAsyncCallbackInput* AsyncInput = AsyncCallback->GetProducerInputData_External();
	AsyncInput->Reset();
	AsyncInput->InputData.SetNum(Backends.Num());

	double DeltaSeconds = 0.0;
	if (const UWorld* World = GetWorld())
	{
		if (const FPhysScene* Scene = World->GetPhysicsScene())
		{
			if (const Chaos::FPhysicsSolver* Solver = Scene->GetSolver())
			{
				if (Solver->IsUsingAsyncResults())
				{
					DeltaSeconds = Solver->GetAsyncDeltaTime();
				}
				else
				{
					DeltaSeconds = World->GetDeltaSeconds();
				}
			}
		}
	}

	auto LambdaParallelUpdate = [NetPhysicsTickOffset, PhysicsStep, NumSteps, AsyncInput, DeltaSeconds, this](int32 Idx) {
		Backends[Idx]->ProduceInputData(PhysicsStep, NumSteps, DeltaSeconds, NetPhysicsTickOffset, AsyncInput->InputData[Idx]);
	};

	const bool ForceSingleThread = UE::ChaosMover::CVars::bForceSingleThreadedGT;
	Chaos::PhysicsParallelFor(Backends.Num(), LambdaParallelUpdate, ForceSingleThread);
}

void UChaosMoverSubsystem::OnPostPhysicsTick(FChaosScene* Scene)
{
	if (!AsyncCallback)
	{
		return;
	}

	const bool ForceSingleThread = UE::ChaosMover::CVars::bForceSingleThreadedGT;

	// Pop each async output
	while (Chaos::TSimCallbackOutputHandle<UE::ChaosMover::FAsyncCallbackOutput> AsyncOutput = AsyncCallback->PopFutureOutputData_External())
	{
		auto LambdaParallelUpdate = [&AsyncOutput, this](int32 Idx) {
			if (UChaosMoverBackendComponent* Backend = AsyncCallback->Backends[Idx].Get())
			{
				Backend->ConsumeOutputData(AsyncOutput->TimeStep[Idx], AsyncOutput->OutputData[Idx]);
			}
		};

		Chaos::PhysicsParallelFor(AsyncCallback->Backends.Num(), LambdaParallelUpdate, ForceSingleThread);
	}

	double ResultsTime = 0.0;
	if (Scene != nullptr)
	{
		if (const Chaos::FPhysicsSolver* Solver = Scene->GetSolver())
		{
			ResultsTime = Solver->GetPhysicsResultsTime_External();
		}
	}

	// Call finalize frame
	auto LambdaParallelUpdate = [ResultsTime, this](int32 Idx) {
		if (UChaosMoverBackendComponent* Backend = AsyncCallback->Backends[Idx].Get())
		{
			Backend->FinalizeFrame(ResultsTime);
		}
	};

	Chaos::PhysicsParallelFor(AsyncCallback->Backends.Num(), LambdaParallelUpdate, ForceSingleThread);
}

int32 UChaosMoverSubsystem::GetNetworkPhysicsTickOffset() const
{
	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PlayerController = World->GetFirstPlayerController())
		{
			return PlayerController->GetNetworkPhysicsTickOffset();
		}
	}

	return 0;
}