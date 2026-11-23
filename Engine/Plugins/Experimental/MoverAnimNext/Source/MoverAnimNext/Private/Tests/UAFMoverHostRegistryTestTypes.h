// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MoverSimulation.h"

#include "UAFMoverHostRegistryTestTypes.generated.h"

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
