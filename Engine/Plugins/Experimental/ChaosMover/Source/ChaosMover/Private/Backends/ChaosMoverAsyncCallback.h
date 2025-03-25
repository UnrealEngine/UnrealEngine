// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/SimCallbackObject.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"

class UChaosMoverBackendComponent;

namespace UE::ChaosMover
{
	class FSimulation;

	struct FAsyncCallbackInput : public Chaos::FSimCallbackInput
	{
		TArray<FSimulationInputData> InputData;
		void Reset()
		{
			InputData.Empty();
		}
	};

	struct FAsyncCallbackOutput : public Chaos::FSimCallbackOutput
	{
		TArray<FSimulationOutputData> OutputData;
		TArray<FMoverTimeStep> TimeStep;
		void Reset()
		{
			OutputData.Empty();
			TimeStep.Empty();
		}
	};

	class FAsyncCallback : public Chaos::TSimCallbackObject<
		FAsyncCallbackInput,
		FAsyncCallbackOutput,
		Chaos::ESimCallbackOptions::Presimulate |
		Chaos::ESimCallbackOptions::ContactModification |
		Chaos::ESimCallbackOptions::Rewind>
	{
	public:
		virtual ~FAsyncCallback();

		TArray<TSharedPtr<UE::ChaosMover::FSimulation>> Simulations;
		TArray<TWeakObjectPtr<UChaosMoverBackendComponent>> Backends;
		Chaos::FPhysicsSolver* PhysicsSolver;
		int32 NetworkPhysicsTickOffset = 0;

	protected:
		virtual void OnPreSimulate_Internal() override;
		virtual void OnContactModification_Internal(Chaos::FCollisionContactModifier& Modifier) override;
	};
}