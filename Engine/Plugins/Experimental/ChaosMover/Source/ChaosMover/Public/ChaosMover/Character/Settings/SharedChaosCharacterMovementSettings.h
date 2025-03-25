// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovementMode.h"
#include "SharedChaosCharacterMovementSettings.generated.h"

/**
 * SharedChaosCharacterMovementSettings: collection of settings that are shared between the chaos character movement modes
 */
UCLASS(BlueprintType)
class CHAOSMOVER_API USharedChaosCharacterMovementSettings : public UObject, public IMovementSettingsInterface
{
	GENERATED_BODY()

	virtual FString GetDisplayName() const override
	{
		return GetName();
	}

public:
	float GetMaxWalkableSlopeCosine() const
	{
		return MaxWalkSlopeCosine;
	}

protected:
	/** Walkable slope angle, represented as cosine(max slope angle) for performance reasons. Ex: for max slope angle of 30 degrees, value is cosine(30 deg) = 0.866 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Ground Movement", BlueprintSetter=SetMaxWalkableSlopeAngle, meta = (ClampMin = "0", UIMin = "0", ClampMax = "90", UIMax = "90", ForceUnits = "degrees"))
	float MaxWalkableSlopeAngle = 45.0f;

	UFUNCTION(BlueprintSetter)
	void SetMaxWalkableSlopeAngle(float Value)
	{
		MaxWalkSlopeCosine = FMath::Cos(FMath::DegreesToRadians(MaxWalkableSlopeAngle));
	}

	float MaxWalkSlopeCosine = 0.71f;
};