// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadencePhysicsPacing.h"

#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "PBDRigidsSolver.h"

namespace UE::Cadence::Pacing
{
	int32 DispatchStepCapFor(int32 MaxStepsPerFrame, int32 PendingStepTasks)
	{
		return FMath::Max(0, MaxStepsPerFrame - FMath::Max(0, PendingStepTasks));
	}

	int32 RequestedSteps(double CarrySeconds, double FrameDelta, double StepSeconds)
	{
		/** No fixed step (no solver, or a solver not yet stepping): a frame asks for no steps. */
		if (StepSeconds <= 0.0)
		{
			return 0;
		}
		/** FPhysicsSolverBase adds the frame's float delta to its float accumulator and floors the quotient by its float step: the same arithmetic, so the boundary agrees. */
		const float Accumulated = static_cast<float>(CarrySeconds) + static_cast<float>(FrameDelta);
		return FMath::Max(0, FMath::FloorToInt32(Accumulated / static_cast<float>(StepSeconds)));
	}

	double ForwardDeltaUnderCap(double FrameDelta, double CarrySeconds, double StepSeconds, int32 StepCap)
	{
		if (StepCap < 0 || StepSeconds <= 0.0)
		{
			return FMath::Max(0.0, FrameDelta);
		}
		/** The steps the frame asks for past the cap never run, on either side: what the clock advances is the delta less those steps, never below 0. */
		const int32 Requested = RequestedSteps(CarrySeconds, FrameDelta, StepSeconds);
		return FMath::Max(0.0, FrameDelta - static_cast<double>(FMath::Max(0, Requested - StepCap)) * StepSeconds);
	}


	double CappedEndPosition(double CarrySeconds, double FrameDelta, double StepSeconds, int32 StepCap)
	{
		/** No fixed step: no position in steps to end at. */
		if (StepSeconds <= 0.0)
		{
			return 0.0;
		}
		return (CarrySeconds + ForwardDeltaUnderCap(FrameDelta, CarrySeconds, StepSeconds, StepCap)) / StepSeconds;
	}

	int32 ReadDispatchStepCap(Chaos::FPBDRigidsSolver* Solver)
	{
		static IConsoleVariable* BlockModeCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.AsyncPhysicsBlockMode"));
		static IConsoleVariable* MaxStepsCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.MaxPhysicsStepsPerGameTick"));
		if (BlockModeCVar == nullptr || MaxStepsCVar == nullptr || BlockModeCVar->GetInt() != 2)
		{
			return INDEX_NONE;
		}
		/** The cap counts fixed async steps: a FixedSync solver blocks for every step and drops none, and a solver not stepping a fixed dt takes one step of the frame's own length, so neither has a cap to predict. */
		if (Solver != nullptr && (!Solver->IsUsingFixedDt() || Solver->GetStepMode() == Chaos::EPhysicsSolverStepMode::FixedSync))
		{
			return INDEX_NONE;
		}
		/** The solver's own count, the atomic it subtracts at the dispatch: a task that completes between this read and the dispatch lets one more step run than predicted. */
		return DispatchStepCapFor(MaxStepsCVar->GetInt(), (Solver != nullptr) ? Solver->GetNumPendingSolverAdvanceTasks_External() : 0);
	}
}
