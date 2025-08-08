// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MovementMode.h"
#include "MoverTypes.h"
#include "SmoothWalkingState.generated.h"

/**
* Internal state data for the SpringWalkingState
*/
USTRUCT()
struct FSmoothWalkingState : public FMoverDataStructBase
{
	GENERATED_BODY()
	
	virtual UScriptStruct* GetScriptStruct() const override;
	virtual FMoverDataStructBase* Clone() const override;
	virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	virtual void ToString(FAnsiStringBuilderBase& Out) const override;
	virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;


	// Acceleration of internal spring model
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector Accel = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector IntermediateVelocity = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector TurningAccel = FVector::ZeroVector;

	// Angular velocity of internal spring model in radians per second
	UPROPERTY(BlueprintReadOnly, Category = "Mover|Experimental")
	FVector CurrentAngularVelocity = FVector::ZeroVector;
};
