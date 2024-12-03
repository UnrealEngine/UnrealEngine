// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MovementMode.h"
#include "AsyncFlyingMode.generated.h"

class UCommonLegacyMovementSettings;


/**
 * AsyncFlyingMode: a default movement mode for moving through the air freely, but still interacting with blocking geometry. The
 * moving actor will remain upright vs the movement plane.
 * This mode is threadsafe, and simulates movement without actually modifying any scene component(s).
 */
UCLASS(Blueprintable, BlueprintType, Experimental)
class MOVER_API UAsyncFlyingMode : public UBaseMovementMode
{
	GENERATED_UCLASS_BODY()


public:
	UFUNCTION(BlueprintCallable, Category=Mover)
	virtual void OnGenerateMove(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;

	UFUNCTION(BlueprintCallable, Category=Mover)
	virtual void OnSimulationTick(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;

protected:
	virtual void OnRegistered(const FName ModeName) override;
	virtual void OnUnregistered() override;

	TObjectPtr<const UCommonLegacyMovementSettings> CommonLegacySettings;
};
