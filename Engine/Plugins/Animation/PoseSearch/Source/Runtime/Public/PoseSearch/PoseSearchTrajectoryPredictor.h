// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "PoseSearchTrajectoryPredictor.generated.h"

struct FPoseSearchQueryTrajectory;


UINTERFACE(BlueprintType, NotBlueprintable, Experimental)
class POSESEARCH_API UPoseSearchTrajectoryPredictorInterface : public UInterface
{
	GENERATED_BODY()
};

/**
 * PoseSearchTrajectoryPredictor: API for an object to implement to act as a predictor of the future trajectory for motion matching animation purposes
 */
class IPoseSearchTrajectoryPredictorInterface : public IInterface
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintCallable, Category = "Animation|PoseSearch|Experimental")
	virtual void Predict(FPoseSearchQueryTrajectory& InOutTrajectory, int32 NumPredictionSamples, float SecondsPerPredictionSample, int32 NumHistorySamples) = 0;

	UFUNCTION(BlueprintCallable, Category="Animation|PoseSearch|Experimental")
	virtual void GetGravity(FVector& OutGravityAccel) = 0;

	UFUNCTION(BlueprintCallable, Category = "Animation|PoseSearch|Experimental")
	virtual void GetCurrentState(FVector& OutPosition, FQuat& OutFacing, FVector& OutVelocity) = 0;

	UFUNCTION(BlueprintCallable, Category = "Animation|PoseSearch|Experimental")
	virtual void GetVelocity(FVector& OutVelocity) = 0;
};
