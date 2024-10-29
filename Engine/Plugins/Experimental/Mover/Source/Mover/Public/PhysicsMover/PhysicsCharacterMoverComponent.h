// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "PhysicsCharacterMoverComponent.generated.h"


UCLASS(BlueprintType, meta = (BlueprintSpawnableComponent))
class MOVER_API UPhysicsCharacterMoverComponent : public UCharacterMoverComponent
{
	GENERATED_BODY()

public:

	UPhysicsCharacterMoverComponent();
	
	virtual void BeginPlay() override;

protected:

	UFUNCTION()
	virtual void OnMoverPreMovement(const FMoverTimeStep& TimeStep, const FMoverInputCmdContext& InputCmd, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	UFUNCTION()
	virtual void OnMoverPostSimulationTick(const FMoverTimeStep& TimeStep);

	virtual void OnMoverPreSimulationTick(const FMoverTimeStep& TimeStep, const FMoverInputCmdContext& InputCmd) override {};

private:

	// Keeps track of post processing that needs to take place on the game thread, after the stance is processed in the simulation tick.
	bool bStancePostProcessed = false;
};
