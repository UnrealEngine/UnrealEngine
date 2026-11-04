// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineStraightTrajectoryGenerator.h"
#include "AnimGenOfflineGeneratorSection.h"
#include "AnimGenOfflineLog.h"
#include "AnimGenOfflineHelpers.h"
#include "MovieScene.h"
#include "Sections/MovieScene3DAttachSection.h"

bool UAnimGenOfflineStraightTrajectoryGenerator::GenerateTrajectorySpline(UMovieScene* MovieScene,
                                                                          UCineSplineComponent& SplineComponent,
                                                                          UAnimGenOfflineGeneratorSection& GeneratorSection,
                                                                          UMovieScene3DAttachSection& AttachSection)
{
	using namespace UE::AnimGenOffline;

	if (!ValidateSettings())
	{
		return false;
	}

	TArray<FAnimGenOfflineTrajectoryKey> Samples;
	if (!CreateSamples(MovieScene, Samples) || Samples.Num() < 2)
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Straight trajectory generation failed to create samples.");
		return false;
	}

	const double SectionDurationSeconds = Samples.Last().TimeInSeconds;
	const TRange<FFrameNumber> SectionRange = FAnimGenOfflineHelpers::CalcSectionRange(MovieScene,
		GeneratorSection.GetInclusiveStartFrame(),
		SectionDurationSeconds);
	if (SectionRange.IsEmpty() || SectionRange.IsDegenerate())
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Straight trajectory generation failed as the section range is empty or invalid.");
		return false;
	}

	// Convert the time-spaced samples to spline points. Linear interpolation matches the straight-line
	// motion and uniform 0->1 traversal preserves the speed profile encoded in the sample positions.
	const int32 NumSamples = Samples.Num();
	TArray<FTransform> GeneratedTransforms;
	GeneratedTransforms.SetNum(NumSamples);
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		GeneratedTransforms[SampleIndex] = FTransform(Samples[SampleIndex].Rotation, Samples[SampleIndex].Position);
	}

	GeneratorSection.SetRange(SectionRange);
	AttachSection.SetRange(SectionRange);

	CreateTrajectorySpline(SplineComponent, GeneratedTransforms, ESplinePointType::Linear);

	if (!CreateSplineOffsetKeyframes(MovieScene, SectionRange, SplineComponent))
	{
		UE_LOGFMT(LogAnimGenOffline, Error, "Straight trajectory generation failed to create spline keyframes.");
		return false;
	}

	return true;
}

bool UAnimGenOfflineStraightTrajectoryGenerator::ValidateSettings() const
{
	if (Mode == EAnimGenOfflineTrajectoryMode::Duration && Duration <= 0.0)
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Straight Trajectory Generator: The duration specified cannot be 0 or smaller.");
		return false;
	}

	if (Mode == EAnimGenOfflineTrajectoryMode::Distance && Distance <= 0.0)
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Straight Trajectory Generator: The distance specified cannot be 0 or smaller.");
		return false;
	}

	if (StartSpeed < -SMALL_NUMBER)
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Straight Trajectory Generator: The start speed cannot be negative.");
		return false;
	}

	if (TargetSpeed < -SMALL_NUMBER)
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Straight Trajectory Generator: The target speed cannot be negative.");
		return false;
	}

	if (TransitionPoint < -SMALL_NUMBER || TransitionPoint >= 100.0 + SMALL_NUMBER)
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Straight Trajectory Generator: The transition point must be between be in range of 0 to 100.");
		return false;
	}

	if (FMath::IsNearlyZero(StartSpeed) && !FMath::IsNearlyZero(TransitionPoint))
	{
		UE_LOGFMT(LogAnimGenOffline, Warning, "Straight Trajectory Generator: The transition point has to be zero with a zero start speed.");
		return false;
	}

	return true;
}

bool UAnimGenOfflineStraightTrajectoryGenerator::CreateSamples(const UMovieScene* MovieScene,
                                                               TArray<FAnimGenOfflineTrajectoryKey>& OutSamples) const
{
	using namespace UE::AnimGenOffline;

	// Calculate the duration of our trajectory, in seconds.
	const double TransitionAlpha = TransitionPoint / 100.0;
	double FirstPartDuration;
	double SecondPartDuration;
	if (Mode == EAnimGenOfflineTrajectoryMode::Distance)
	{
		if (!FMath::IsNearlyZero(StartSpeed))
		{
			// Constant-velocity portion: t = d / v.
			FirstPartDuration = (Distance * TransitionAlpha) / StartSpeed;
			SecondPartDuration = (FMath::Abs(StartSpeed + TargetSpeed) > UE_SMALL_NUMBER)
				? (2.0 * Distance * (1.0 - TransitionAlpha)) / (StartSpeed + TargetSpeed)
				: 0.0;
		}
		else
		{
			FirstPartDuration = 0.0;
			SecondPartDuration = (FMath::Abs(StartSpeed + TargetSpeed) > UE_SMALL_NUMBER)
				? (2.0 * Distance) / (StartSpeed + TargetSpeed)
				: 0.0;
		}
	}
	else
	{
		FirstPartDuration = Duration * TransitionAlpha;
		SecondPartDuration = Duration * (1.0 - TransitionAlpha);
	}

	const double FullSectionDuration = FirstPartDuration + SecondPartDuration;
	if (FullSectionDuration < 0.0)
	{
		return false;
	}

	const FQuat ActorRotationQuat = FQuat::MakeFromEuler(FVector(0, 0, ActorRotationOffset));
	const FVector DirectionVector = GetDirectionVector(Direction);

	const FVector PositionAtTransitionPoint = DirectionVector * StartSpeed * FirstPartDuration;

	// Start to MidPoint has constant velocity, so two keyframes suffice. MidPoint to EndPoint may
	// speed up or slow down, so it needs multiple keyframes to capture the velocity changes.

	// Add the start point.
	OutSamples.Add({
		.TimeInSeconds = 0.0,
		.Position = FVector::ZeroVector,
		.Rotation = ActorRotationQuat
	});

	// Mid-point (the end of the constant velocity).
	OutSamples.Add({
		.TimeInSeconds = FirstPartDuration,
		.Position = PositionAtTransitionPoint,
		.Rotation = ActorRotationQuat
	});

	// Generate keyframes for the end section. Use the average velocity per step (trapezoidal
	// integration) so the trajectory lands at the correct end position for linearly varying speed.
	const double FrameRate = FMath::Max(MovieScene->GetDisplayRate().AsDecimal(), 120.0);
	const int32 NumSteps = FMath::CeilToInt(SecondPartDuration * FrameRate);
	const double SecondsPerStep = NumSteps > 0
		? SecondPartDuration / static_cast<double>(NumSteps)
		: 0.0;
	FVector CurrentPosition = PositionAtTransitionPoint;
	double CurrentTime = FirstPartDuration;
	for (int32 StepIndex = 0; StepIndex < NumSteps; StepIndex++)
	{
		CurrentTime += SecondsPerStep;
		const double AlphaPrev = StepIndex / static_cast<double>(NumSteps);
		const double AlphaCurr = (StepIndex + 1) / static_cast<double>(NumSteps);
		const double VelocityAvg = 0.5 * (FMath::Lerp(StartSpeed, TargetSpeed, AlphaPrev) +
			FMath::Lerp(StartSpeed, TargetSpeed, AlphaCurr));
		CurrentPosition += DirectionVector * SecondsPerStep * VelocityAvg;

		OutSamples.Add({
			.TimeInSeconds = CurrentTime,
			.Position = CurrentPosition,
			.Rotation = ActorRotationQuat
		});
	}

	return true;
}
