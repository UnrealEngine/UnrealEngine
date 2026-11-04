// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimGenOfflineTrajectoryGenerator.h"
#include "AnimGenOfflineStraightTrajectoryGenerator.generated.h"

/** A procedural trajectory generator that generates a straight path trajectory with speed control. */
UCLASS(MinimalAPI, DisplayName="Straight Trajectory")
class UAnimGenOfflineStraightTrajectoryGenerator final : public UAnimGenOfflineTrajectoryGenerator
{
	GENERATED_BODY()

public:
	//~ Begin UAnimGenOfflineTrajectoryGenerator overrides.
	virtual bool GenerateTrajectorySpline(UMovieScene* MovieScene,
	                                      UCineSplineComponent& SplineComponent,
	                                      UAnimGenOfflineGeneratorSection& GeneratorSection,
	                                      UMovieScene3DAttachSection& AttachSection) override;
	//~ End UAnimGenOfflineTrajectoryGenerator overrides.

private:
	bool ValidateSettings() const;
	bool CreateSamples(const UMovieScene* MovieScene, TArray<FAnimGenOfflineTrajectoryKey>& OutSamples) const;

private:
	// The actor rotation offset, in degrees.
	// This can be used to make strafes or backward movement.
	UPROPERTY(EditAnywhere, Category = "", meta=(Units="degrees"))
	double ActorRotationOffset = 0.0;

	// What direction should the trajectory point to?
	UPROPERTY(EditAnywhere, Category = "")
	EAnimGenOfflineTrajectoryDirection Direction = EAnimGenOfflineTrajectoryDirection::Forward;

	// Specifies whether we want to define the duration in seconds, or the distance traveled for this trajectory.
	UPROPERTY(EditAnywhere, Category = "")
	EAnimGenOfflineTrajectoryMode Mode = EAnimGenOfflineTrajectoryMode::Duration;

	// The duration of the trajectory animation.
	UPROPERTY(EditAnywhere, Category = "",
		meta=(ClampMin="0.1", ForceUnits="seconds", EditCondition="Mode == EAnimGenOfflineTrajectoryMode::Duration", EditConditionHides))
	double Duration = 3.0; // 3 seconds.

	// The total distance to travel.
	UPROPERTY(EditAnywhere, Category = "",
		meta=(ClampMin="0.1", Units="cm", EditCondition="Mode == EAnimGenOfflineTrajectoryMode::Distance", EditConditionHides))
	double Distance = 500.0; // 5 meters.

	// The start speed, which is the initial speed.
	UPROPERTY(EditAnywhere, Category = "", meta=(ClampMin="0.0", Units="cm/s"))
	double StartSpeed = 0.0;

	// The target speed, which is the speed at the end point.
	UPROPERTY(EditAnywhere, Category = "", meta=(ClampMin="0.0", Units="cm/s"))
	double TargetSpeed = 138.889; // 5 km/h, which is normal walking speed.

	// The point at which we start the transition from start to target speed.
	UPROPERTY(EditAnywhere, Category = "", meta=(ClampMin="0.0", ClampMax="100.0", ForceUnits="percent"))
	double TransitionPoint = 50.0;
};
