// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MovementMode.h"
#include "MoverComponent.h"
#include "MoverSimulation.h"

#include "UAFMoverHostRegistryTestTypes.generated.h"

// Moves forward at ForwardSpeed and turns at YawRateDegrees, whatever the input
UCLASS(Transient)
class UUAFMoverTestTurningMode : public UBaseMovementMode
{
	GENERATED_BODY()

public:
	static constexpr double ForwardSpeed = 200.0;
	static constexpr double YawRateDegrees = 90.0;

	virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
};

// A Mover component whose current mode a test sets directly, without a world or a backend
UCLASS(Transient)
class UUAFMoverTestMoverComponent : public UMoverComponent
{
	GENERATED_BODY()

public:
	void SetCurrentModeName(FName ModeName);
};

// Simulation classes the host registry test registers factories for
UCLASS(Transient)
class UUAFMoverHostTestSimulationBase : public UMoverSimulation
{
	GENERATED_BODY()
};

UCLASS(Transient)
class UUAFMoverHostTestSimulationDerived : public UUAFMoverHostTestSimulationBase
{
	GENERATED_BODY()
};
