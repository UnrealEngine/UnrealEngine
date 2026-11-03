// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineImportedTrajectoryGenerator.h"
#include "AnimGenOfflineGeneratorSection.h"
#include "AnimGenOfflineLog.h"
#include "AnimGenOfflineHelpers.h"
#include "AnimGenOfflineSplineHelpers.h"
#include "Animation/AnimSequence.h"
#include "Sections/MovieScene3DAttachSection.h"

bool UAnimGenOfflineImportedTrajectoryGenerator::GenerateTrajectorySpline(UMovieScene* MovieScene,
                                                                          UCineSplineComponent& SplineComponent,
                                                                          UAnimGenOfflineGeneratorSection& GeneratorSection,
                                                                          UMovieScene3DAttachSection& AttachSection)
{
	using namespace UE::AnimGenOffline;

	// Try to load the referenced anim sequence.
	UAnimSequence* SourceAnimSequence = AnimSequence.LoadSynchronous();
	if (!SourceAnimSequence)
	{
		UE_LOGFMT(LogAnimGenOffline, Error, "UAnimGenOfflineImportedTrajectoryGenerator failed to load animation sequence {AnimSequence}",
			AnimSequence.ToSoftObjectPath().ToString());
		return false;
	}
	SourceAnimSequence->WaitOnExistingCompression();

	// Sample the root transforms in the source animation sequence.
	TArray<FTransform> SampledTransforms;
	double SampleSpacing = 0.0;
	double Duration = 0.0;
	constexpr double MaxDuration = -1.0; // -1 will make it imports the full anim.
	if (!SampleRootTransforms(*SourceAnimSequence, SampledTransforms, MaxDuration, SampleSpacing, Duration))
	{
		UE_LOGFMT(LogAnimGenOffline, Error,
			"UAnimGenOfflineImportedTrajectoryGenerator failed to extract root trajectory from animation sequence {AnimSequence}",
			AnimSequence.ToSoftObjectPath().ToString());
		return false;
	}

	// Make the size of our generator section the same as the transform section.
	GeneratorSection.SetDurationInSeconds(Duration);
	AttachSection.SetRange(GeneratorSection.GetRange());

	// Perform the point reduction.
	// This does nothing if the ReductionSettings.bReduceSplinePoints is set to false.
	FAnimGenOfflineSplineHelpers::ReduceTransformsLinear(SampledTransforms, ReductionSettings);

	// Create the spline from the sampled transforms.
	CreateTrajectorySpline(SplineComponent, SampledTransforms);

	// Create the two keyframes that make us traverse the whole spline over the duration.
	if (!CreateSplineOffsetKeyframes(MovieScene, GeneratorSection.GetRange(), SplineComponent))
	{
		UE_LOGFMT(LogAnimGenOffline, Error,
			"UAnimGenOfflineImportedTrajectoryGenerator failed to create spline keyframes for spline for anim sequence {AnimSequence}",
			AnimSequence.ToSoftObjectPath().ToString());
		return false;
	}

	return true;
}

bool UAnimGenOfflineImportedTrajectoryGenerator::IsReadyToGenerateTrajectory() const
{
	return !AnimSequence.IsNull();
}

void UAnimGenOfflineImportedTrajectoryGenerator::SetAnimSequence(const TSoftObjectPtr<UAnimSequence>& InAnimSequence)
{
	AnimSequence = InAnimSequence;
}

TSoftObjectPtr<UAnimSequence>& UAnimGenOfflineImportedTrajectoryGenerator::GetAnimSequence()
{
	return AnimSequence;
}

bool UAnimGenOfflineImportedTrajectoryGenerator::SampleRootTransforms(const UAnimSequence& SourceAnimSequence,
                                                                      TArray<FTransform>& OutTransforms,
                                                                      double MaxDuration,
                                                                      double& OutSampleSpacing,
                                                                      double& OutDuration)
{
	OutTransforms.Reset();

	// Make sure we have a valid skeleton.
	OutDuration = 0.0;
	if (!SourceAnimSequence.GetSkeleton())
	{
		OutSampleSpacing = 1.0 / 30.0;
		UE_LOGFMT(LogAnimGenOffline, Error,
			"UAnimGenOfflineImportedTrajectoryGenerator::SampleRootTransforms: Missing skeleton on anim sequence {SourceAnimSequence}",
			SourceAnimSequence.GetName());
		return false;
	}

	// Make sure we have more than one key in the animation, as otherwise we can't really sample it.
	const int32 NumKeys = SourceAnimSequence.GetNumberOfSampledKeys();
	if (NumKeys <= 1)
	{
		OutSampleSpacing = 1.0 / 30.0;
		UE_LOGFMT(LogAnimGenOffline, Warning,
			"UAnimGenOfflineImportedTrajectoryGenerator::SampleRootTransforms: There is no animation data inside anim sequence {SourceAnimSequence}",
			SourceAnimSequence.GetName());
		return false;
	}

	// Calculate the sample duration and sample spacing.
	const double SequenceLength = SourceAnimSequence.GetPlayLength();
	const double SampleSpacing = SequenceLength / (NumKeys - 1);
	OutSampleSpacing = SampleSpacing;
	OutDuration = (MaxDuration > 0)
		? FMath::Min(SequenceLength, MaxDuration)
		: SequenceLength;

	// Now loop over the sample points, sample them from the anim sequence, and store the transforms.
	OutTransforms.Reserve(NumKeys);
	FTransform RootTransform;
	for (int32 KeyIndex = 0; KeyIndex < NumKeys; ++KeyIndex)
	{
		const double Time = KeyIndex * SampleSpacing;
		if (MaxDuration > 0 && Time > MaxDuration)
		{
			break;
		}

		constexpr int32 RootBoneIndex = 0; // We assume the root is index 0.
		FAnimExtractContext Context(Time);
		SourceAnimSequence.GetBoneTransform(RootTransform, FSkeletonPoseBoneIndex(RootBoneIndex), Context, false);

		OutTransforms.Add(RootTransform);
	}

	return !OutTransforms.IsEmpty();
}
