// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DefaultMovementSet/Modes/WalkingMode.h"
#include "SimpleWalkingMode.generated.h"

#define UE_API MOVER_API

/**
 * Basic walking mode that implements the ground based walking
 */
UCLASS(BlueprintType, Abstract)
class USimpleWalkingMode : public UWalkingMode
{
	GENERATED_BODY()

public:

	UE_API virtual void GenerateMove_Implementation(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;

	// Override this to make a simple walking mode
	UE_API virtual void GenerateWalkMove(const FMoverTickStartData& StartState, float DeltaSeconds, const FVector& DesiredVelocity,
	                                     const FQuat& DesiredFacing, FVector& InOutVelocity, FQuat& InOutFacing) const;
};

#undef UE_API
