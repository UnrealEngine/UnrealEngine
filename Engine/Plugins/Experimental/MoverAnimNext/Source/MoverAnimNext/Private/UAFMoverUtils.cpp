// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFMoverUtils.h"

#include "MovementMode.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"

namespace UE::UAF::Mover
{
	bool PredictTrajectoryWithMoverComponent(
		UMoverComponent& MoverComp,
		const FMoverTimeStep& TimeStep,
		const FMoverTickStartData& StartState,
		int32 NumSteps,
		float SecondsPerStep,
		FUAFMoverPredictedTrajectory& Out)
	{
		check(IsInGameThread());
		Out = FUAFMoverPredictedTrajectory();

		// Without a current mode the base implementation returns default samples at the origin
		if (!MoverComp.GetMovementMode() || NumSteps <= 0 || !StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
		{
			return false;
		}

		FMoverPredictTrajectoryParams Params;
		Params.NumPredictionSamples = NumSteps;
		Params.SecondsPerSample = SecondsPerStep;
		Params.OptionalStartSyncState = StartState.SyncState;
		Params.OptionalStartAuxState = StartState.AuxState;
		Params.OptionalInputCmds.Add(StartState.InputCmd);
		FMoverTime StartTime;
		StartTime.FrameCount = TimeStep.ServerFrame;
		StartTime.TimeMs = TimeStep.BaseSimTimeMs;
		Params.OptionalStartTime = StartTime;

		// The base implementation runs on the component's simulation, whatever component subclass overrides it
		const TArray<FTrajectorySampleInfo> Samples = MoverComp.UMoverComponent::GetPredictedTrajectory(Params);
		if (Samples.Num() != NumSteps)
		{
			return false;
		}

		// Deltas[0] is the identity at the base transform; each later delta is relative to the previous sample
		Out.BaseTransform = Samples[0].Transform;
		Out.Deltas.Reserve(NumSteps);
		for (int32 Index = 0; Index < NumSteps; ++Index)
		{
			FTrajectorySampleInfo& Delta = Out.Deltas.Add_GetRef(Samples[Index]);
			Delta.Transform = (Index > 0) ? Samples[Index].Transform.GetRelativeTransform(Samples[Index - 1].Transform) : FTransform::Identity;
		}
		return true;
	}
}
