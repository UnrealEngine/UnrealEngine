// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineCircularTrajectoryGenerator.h"
#include "AnimGenOfflineGeneratorSection.h"
#include "AnimGenOfflineLog.h"
#include "AnimGenOfflineHelpers.h"
#include "AnimGenOfflineSplineHelpers.h"
#include "MovieScene.h"
#include "Sections/MovieScene3DAttachSection.h"
#include "Sections/MovieScene3DTransformSection.h"

bool UAnimGenOfflineCircularTrajectoryGenerator::GenerateTrajectorySpline(UMovieScene* MovieScene,
                                                                          UCineSplineComponent& SplineComponent,
                                                                          UAnimGenOfflineGeneratorSection& GeneratorSection,
                                                                          UMovieScene3DAttachSection& AttachSection)
{
	using namespace UE::AnimGenOffline;

	if (!ensure(Velocity > 0.0f))
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Circular trajectory generation failed because Velocity must be greater than 0.");
		return false;
	}

	// Calculate how much time is needed to traverse the full circle.
	// Velocity is in km/h, Radius is in cm. Convert velocity to cm/s: km/h * (100000 cm/km) / (3600 s/h)
	const double NumFullCircles = Degrees / 360.0;
	const double VelocityCmPerSec = Velocity * (100000.0 / 3600.0);
	const double NumSeconds = (UE_TWO_PI * Radius * NumFullCircles) / VelocityCmPerSec;

	// Calculate the section range, based on the start frame and duration in seconds.
	const TRange<FFrameNumber> SectionRange = FAnimGenOfflineHelpers::CalcSectionRange(MovieScene, GeneratorSection.GetInclusiveStartFrame(),
		NumSeconds);
	if (SectionRange.IsEmpty() || SectionRange.IsDegenerate())
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Circular trajectory generation failed as the section range is empty or invalid.");
		return false;
	}

	// Calculate the number of frames we need.
	const FFrameRate TargetFrameRate(60, 1);
	const int32 NumFrames = CalcNumFramesNeeded(MovieScene, SectionRange, TargetFrameRate);
	if (NumFrames == 0)
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Circular trajectory generation failed as the duration of the trajectory would be zero.");
		return false;
	}

	const int32 NumKeys = NumFrames + 1;

	// Create the transforms array, which is later used to generate the actual keyframes.
	TArray<FTransform> GeneratedTransforms;
	GeneratedTransforms.SetNum(NumKeys);
	for (int32 KeyIndex = 0; KeyIndex < NumKeys; ++KeyIndex)
	{
		const double T = KeyIndex / static_cast<double>(NumKeys - 1);
		const double Radians = T * UE_TWO_PI * NumFullCircles;

		const double X = Radius * FMath::Cos(Radians);
		const double Y = Radius * FMath::Sin(Radians);

		const FVector Position(X, Y, 0.0);

		FQuat Rotation = FQuat::Identity;
		if (bAlignRotation)
		{
			const FVector Up = FVector::UpVector;

			// Guard against numerical degeneracy in Normalize() (Radius is clamped >= 1.0 by UPROPERTY meta).
			FVector CenterToPointOnCircle = Position;
			if (!CenterToPointOnCircle.Normalize())
			{
				CenterToPointOnCircle = FVector::RightVector;
			}

			// Calculate the tangent vector, used to orient the character.
			FVector Tangent = FVector::CrossProduct(CenterToPointOnCircle, Up);
			Tangent.Normalize();

			// Calculate the character's orientation.
			Rotation = FRotationMatrix::MakeFromXZ(Tangent, Up).ToQuat() * FQuat::MakeFromEuler(FVector(0, 0, ActorRotationOffset));
		}
		else
		{
			Rotation = FQuat::MakeFromEuler(FVector(0, 0, ActorRotationOffset));
		}

		GeneratedTransforms[KeyIndex] = FTransform(Rotation, Position);
	}

	// Perform the point reduction.
	// This does nothing if the ReductionSettings.bReduceSplinePoints is set to false.
	FAnimGenOfflineSplineHelpers::ReduceTransformsLinear(GeneratedTransforms, ReductionSettings);

	// Resize the generator section to match our generated trajectory's duration.
	GeneratorSection.SetRange(SectionRange);
	AttachSection.SetRange(SectionRange);

	// Create the spline from the generated transforms.
	CreateTrajectorySpline(SplineComponent, GeneratedTransforms);

	// Create the two keyframes that make us traverse the whole spline over the duration.
	if (!CreateSplineOffsetKeyframes(MovieScene, SectionRange, SplineComponent))
	{
		UE_LOGFMT(LogAnimGenOffline, Error, "Circular trajectory generation failed to create spline keyframes.");
		return false;
	}

	return true;
}
