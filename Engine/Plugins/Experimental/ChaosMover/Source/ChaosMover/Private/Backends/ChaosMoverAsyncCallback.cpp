// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMoverAsyncCallback.h"

#include "Chaos/Framework/Parallel.h"
#include "ChaosMover/Backends/ChaosMoverBackend.h"
#include "ChaosMover/ChaosMoverDeveloperSettings.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "PBDRigidsSolver.h"

namespace UE::ChaosMover
{
	FAsyncCallback::~FAsyncCallback()
	{
		Simulations.Empty();
	}

	void FAsyncCallback::OnPreSimulate_Internal()
	{
		const FAsyncCallbackInput* AsyncInput = GetConsumerInput_Internal();

		if (!AsyncInput || AsyncInput->InputData.IsEmpty())
		{
			return;
		}

		FMoverTimeStep TimeStep;
		TimeStep.BaseSimTimeMs = GetSimTime_Internal() * 1000.0f;
		TimeStep.StepMs = GetDeltaTime_Internal() * 1000.0f;
		if (PhysicsSolver)
		{
			TimeStep.ServerFrame = PhysicsSolver->GetCurrentFrame() + NetworkPhysicsTickOffset;
			TimeStep.BaseSimTimeMs += NetworkPhysicsTickOffset * TimeStep.StepMs;
			TimeStep.bIsResimulating = PhysicsSolver->GetEvolution()->IsResimming();
		}

		FAsyncCallbackOutput& AsyncOutput = GetProducerOutputData_Internal();
		AsyncOutput.OutputData.SetNum(AsyncInput->InputData.Num());
		AsyncOutput.TimeStep.SetNum(AsyncInput->InputData.Num());

		auto LambdaParallelUpdate = [&TimeStep, &AsyncInput, &AsyncOutput, this](int32 Idx) {
			AsyncOutput.TimeStep[Idx] = TimeStep;
			if (UE::ChaosMover::FSimulation* Simulation = Simulations[Idx].Get())
			{
				Simulation->SimulationTick(TimeStep, AsyncInput->InputData[Idx], AsyncOutput.OutputData[Idx]);
			}
		};

		const bool ForceSingleThread = UE::ChaosMover::CVars::bForceSingleThreadedPT;
		Chaos::PhysicsParallelFor(Simulations.Num(), LambdaParallelUpdate, ForceSingleThread);
	}

	void FAsyncCallback::OnContactModification_Internal(Chaos::FCollisionContactModifier& Modifier)
	{
		auto LambdaParallelUpdate = [&Modifier, this](int32 Idx) {
			if (UE::ChaosMover::FSimulation* Simulation = Simulations[Idx].Get())
			{
				Simulation->ModifyContacts(Modifier);
			}
		};

		const bool ForceSingleThread = UE::ChaosMover::CVars::bForceSingleThreadedPT;
		Chaos::PhysicsParallelFor(Simulations.Num(), LambdaParallelUpdate, ForceSingleThread);
	}
}