// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MovementMode.h"
#include "MoverTypes.h"
#include "SpringWalkingState.generated.h"

/**
* Internal state data for the SpringWalkingState
*/
USTRUCT()
struct FMoverSpringState : public FMoverDataStructBase
{
	GENERATED_BODY()
	
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }
	virtual FMoverDataStructBase* Clone() const override { return new FMoverSpringState(*this); }

	// Velocity of internal spring model. Not necessarily the velocity of the character
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector CurrentVelocity = FVector::ZeroVector;

	// Acceleration of internal spring model
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector CurrentAccel = FVector::ZeroVector;

	// Angular velocity of internal spring model in radians per second
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector CurrentAngularVelocity = FVector::ZeroVector;
};
