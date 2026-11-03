// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimGenOfflineTrajectoryGenerator.h"
#include "AnimGenOfflineGeneratorSection.h"
#include "AnimGenOfflineCircularTrajectoryGenerator.generated.h"

/** A procedural trajectory generator that generates a perfect circular shape. */
UCLASS(MinimalAPI, DisplayName="Circular Trajectory")
class UAnimGenOfflineCircularTrajectoryGenerator final : public UAnimGenOfflineTrajectoryGenerator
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
	// The radius of the circle, which defines how large it is.
	UPROPERTY(EditAnywhere, Category = "", meta=(ClampMin="1.0", Units="cm"))
	float Radius = 200.0f;

	// The number of degrees to traverse along the circle. When you set this to 180 it is a half circle, 360 is one full circle
	// and 720 would be two full circles, etc.
	UPROPERTY(EditAnywhere, Category = "", meta=(ClampMin="1.0", Units="degrees"))
	float Degrees = 360.0f;

	// The constant velocity of the character moving along this circular shape.
	UPROPERTY(EditAnywhere, Category = "", meta=(ClampMin="1", ClampMax="10000.0", ForceUnits="km/h"))
	float Velocity = 5.0f;

	// The rotational offset of the character, in degrees. 90 faces the direction of the circle,
	// -90 moves backwards, 0 or 180 strafe.
	UPROPERTY(EditAnywhere, Category = "", meta=(ClampMin="-180", ClampMax="180", Units="degrees"))
	float ActorRotationOffset = 90.0f;

	// Align the character rotation to the circle tangent so it faces along the circle.
	// The Actor Rotation Offset is applied on top of that.
	UPROPERTY(EditAnywhere, Category = "")
	bool bAlignRotation = true;

	// Spline point reduction settings.
	UPROPERTY(EditAnywhere, Category = "")
	FAnimGenOfflineReductionSettings ReductionSettings = UE::AnimGenOffline::ReductionSettingsEnabled;
};
