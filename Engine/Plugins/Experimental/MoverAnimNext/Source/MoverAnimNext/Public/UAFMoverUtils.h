// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UAFMoverSimulationHost.h"

class UMoverComponent;

// Helper functions for the UAF Mover integration
namespace UE::UAF::Mover
{
	// Predicts NumSteps samples spaced SecondsPerStep apart from StartState, for hosts whose backend steps on the game thread.
	// Runs the component's current movement mode forward with the step's input, without collision or mode changes.
	// Game thread only. Returns false when the component has no current movement mode.
	MOVERANIMNEXT_API bool PredictTrajectoryWithMoverComponent(
		UMoverComponent& MoverComp,
		const FMoverTimeStep& TimeStep,
		const FMoverTickStartData& StartState,
		int32 NumSteps,
		float SecondsPerStep,
		FUAFMoverPredictedTrajectory& Out);
}
