// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/SimCallbackObject.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"

class UChaosMoverBackend;
class UChaosMoverSubsystem;

namespace UE::ChaosMover
{
	struct FAsyncCallbackInput : public Chaos::FSimCallbackInput
	{
		TArray<FSimulationInputData> InputData;
		TArray<TWeakObjectPtr<UChaosMoverBackend>> Backends;
		Chaos::FPhysicsSolver* PhysicsSolver;
		int32 NetworkPhysicsTickOffset;
		// Duration of the solver's fixed step, 0 when the solver does not use one. With a fixed step, a step's mover time is
		// computed from its server frame count multiplied by this duration, so that the same frame has the same time on
		// every machine.
		// It is captured on the game thread and travels with the input because of resimulation with adaptive coalescing
		// (p.Resim.EnableAdaptiveCoalescing): a resimulation step that merges several frames is several times longer than
		// the fixed step, and for such a step both the step's delta time and the solver's async delta time report that
		// longer duration, so the physics thread cannot read the fixed step back.
		double FixedStepMs = 0.0;

		void Reset()
		{
			InputData.Empty();
			Backends.Empty();
			PhysicsSolver = nullptr;
			NetworkPhysicsTickOffset = 0;
			FixedStepMs = 0.0;
		}
	};

	struct FAsyncCallbackOutput : public Chaos::FSimCallbackOutput
	{
		TArray<FSimulationOutputData> OutputData;
		TArray<TWeakObjectPtr<UChaosMoverBackend>> Backends;
		TArray<FMoverTimeStep> TimeStep;
		// Sync state at the rollback destination frame (NewBaseTimeStep), populated only when bIsFirstResimFrame is true.
		TArray<FMoverSyncState> RollbackNewSyncState;
		// Mover time and solver time are two different clocks. When the game thread consumes these outputs, it asks the solver
		// how far the physics results have progressed (the "physics results time"), and that answer is purely local: it is
		// this machine's own solver time. Mover time (FMoverTimeStep::BaseSimTimeMs) is the clock that outputs and events are
		// stamped with, and in a networked game it is server time.
		// This is how far mover time was ahead of the local solver time for this step. The game thread adds it to the physics
		// results time, so it looks up outputs and events on the clock they were stamped with.
		// On the server, and in a game that is not networked, the two clocks agree and, give or take rounding, it is zero.
		double SimTimeShiftMs = 0.0;
		void Reset()
		{
			OutputData.Empty();
			Backends.Empty();
			TimeStep.Empty();
			RollbackNewSyncState.Empty();
			SimTimeShiftMs = 0.0;
		}
	};

	class FAsyncCallback : public Chaos::TSimCallbackObject<
		FAsyncCallbackInput,
		FAsyncCallbackOutput,
		Chaos::ESimCallbackOptions::InjectInputsExternal |
		Chaos::ESimCallbackOptions::ProcessInputsInternal |
		Chaos::ESimCallbackOptions::Presimulate |
		Chaos::ESimCallbackOptions::ContactModification |
		Chaos::ESimCallbackOptions::PostSolve |
		Chaos::ESimCallbackOptions::Rewind>
	{
	public:
		void SetSubsystem(UChaosMoverSubsystem* InSubsystem)
		{
			Subsystem = InSubsystem;
		}

	protected:
		virtual void OnInjectInputs_External(int32 PhysicsStep, int32 NumSteps) override;
		virtual void OnProcessInputs_Internal(int32 PhysicsStep) override;
		virtual void OnPreSimulate_Internal() override;
		virtual void OnContactModification_Internal(Chaos::FCollisionContactModifier& Modifier) override;
		virtual void OnPostSolve_Internal() override;

		void GetCurrentMoverTimeStep(const FAsyncCallbackInput* AsyncInput, FMoverTimeStep& OutMoverTimeStep) const;

		// With bubble resim enabled, determines which backends should resimulate and returns a pointer to ResimulatedBackendIndices
		// Only call this function during resim frames
		const TArray<int32, TInlineAllocator<64>>* DetermineResimulatedBackendIndices(const TArray<TWeakObjectPtr<UChaosMoverBackend>>& InBackends);

		// Array of resimulated backend indices. This array is used only in the resim case.
		// During a resim frame, it is reset and filled in OnProcessInputs_Internal and reused in subsequent callbacks on that same frame, such as OnPreSimulate_Internal
		TArray<int32, TInlineAllocator<64>> ResimulatedBackendIndices;

		UChaosMoverSubsystem* Subsystem = nullptr;
	};
}