// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovementMode.h"
#include "MoveForwardMode.generated.h"

/**
 * Test movement mode that moves the actor along its local forward-facing axis
 */
UCLASS(MinimalAPI, BlueprintType)
class UMoveForwardMode : public UBaseMovementMode
{
	GENERATED_BODY()

public:
	/** Forward speed, in units per second */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MoverTest", meta = (ForceUnits = "cm/s"))
	float Speed = 100.0f;

	// ── UBaseMovementMode overrides ────────────────────────
	virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
};
