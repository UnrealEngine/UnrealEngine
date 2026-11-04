// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineTrajectoryGenerator.h"
#include "AnimGenOfflineHelpers.h"
#include "AnimGenOfflineLog.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Sections/MovieSceneFloatSection.h"
#include "CineSplineComponent.h"
#include "LevelSequence.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimGenOfflineTrajectoryGenerator)

#define LOCTEXT_NAMESPACE "AnimGenOfflineTrajectoryGenerator"

namespace UE::AnimGenOffline
{
	const FAnimGenOfflineReductionSettings ReductionSettingsEnabled = {.bReduceSplinePoints = true};
}

bool UAnimGenOfflineTrajectoryGenerator::GenerateTrajectorySpline(UMovieScene* MovieScene,
                                                                  UCineSplineComponent& SplineComponent,
                                                                  UAnimGenOfflineGeneratorSection& GeneratorSection,
                                                                  UMovieScene3DAttachSection& AttachSection)
{
	ensureMsgf(false, TEXT("Please override the UAnimGenOfflineTrajectoryGenerator::GenerateTrajectorySpline method."));
	return false;
}

bool UAnimGenOfflineTrajectoryGenerator::IsReadyToGenerateTrajectory() const
{
	return true;
}

UMovieScene3DTransformSection* UAnimGenOfflineTrajectoryGenerator::CreateTransformSection(const TRange<FFrameNumber>& Range,
                                                                                          UMovieScene3DTransformTrack& TransformTrack)
{
	UMovieScene3DTransformSection* Section = Cast<UMovieScene3DTransformSection>(TransformTrack.CreateNewSection());
	if (!Section)
	{
		UE_LOGFMT(LogAnimGenOffline, Error, "Transform track created a section that is not a UMovieScene3DTransformSection.");
		return nullptr;
	}
	Section->SetMask(FMovieSceneTransformMask(EMovieSceneTransformChannel::Translation | EMovieSceneTransformChannel::Rotation));
	Section->SetRange(Range);
	Section->SetUseQuaternionInterpolation(true);
	Section->InitialPlacement(TransformTrack.GetAllSections(), Range.GetLowerBoundValue(), Range.Size<FFrameNumber>().Value, true);
	Section->SetCompletionMode(EMovieSceneCompletionMode::KeepState);
	TransformTrack.UMovieSceneTrack::AddSection(*Section);
	return Section;
}

void UAnimGenOfflineTrajectoryGenerator::ClearKeyFrames(UMovieScene3DTransformTrack& TransformTrack)
{
	TransformTrack.Modify();
	TransformTrack.RemoveAllAnimationData();
}

void UAnimGenOfflineTrajectoryGenerator::CreateKeyFrame(const FFrameNumber& FrameNumber,
                                                        TArrayView<FMovieSceneDoubleChannel*> Channels,
                                                        FVector Position,
                                                        double Roll,
                                                        double Pitch,
                                                        double Yaw)
{
	Channels[0]->AddLinearKey(FrameNumber, Position.X);
	Channels[1]->AddLinearKey(FrameNumber, Position.Y);
	Channels[2]->AddLinearKey(FrameNumber, Position.Z);
	Channels[3]->AddLinearKey(FrameNumber, Roll);
	Channels[4]->AddLinearKey(FrameNumber, Pitch);
	Channels[5]->AddLinearKey(FrameNumber, Yaw);
}

FFrameNumber UAnimGenOfflineTrajectoryGenerator::SecondsToFrame(const UMovieScene* MovieScene, double TimeSeconds)
{
	return (TimeSeconds * MovieScene->GetTickResolution()).RoundToFrame();
}


void UAnimGenOfflineTrajectoryGenerator::CreateTrajectorySpline(UCineSplineComponent& SplineComponent,
                                                                const TArray<FTransform>& SampledRootTransforms,
                                                                ESplinePointType::Type PointType)
{
	SplineComponent.ClearSplinePoints(false);

	for (int32 PointIndex = 0; PointIndex < SampledRootTransforms.Num(); ++PointIndex)
	{
		const FTransform& RootTransform = SampledRootTransforms[PointIndex];
		SplineComponent.AddSplinePoint(RootTransform.GetTranslation(), ESplineCoordinateSpace::Local, false);
		SplineComponent.SetPointRotationAtSplinePoint(PointIndex, RootTransform.GetRotation());
		SplineComponent.SetSplinePointType(PointIndex, PointType, false);
		// CineSpline absolute position is 1-based by convention.
		SplineComponent.SetAbsolutePositionAtSplinePoint(PointIndex, static_cast<float>(PointIndex + 1));
	}
	SplineComponent.UpdateSpline();
}

bool UAnimGenOfflineTrajectoryGenerator::CreateSplineOffsetKeyframes(UMovieScene* MovieScene,
                                                                     const TRange<FFrameNumber> Range,
                                                                     const UCineSplineComponent& SplineComponent)
{
	using namespace UE::AnimGenOffline;

	if (!Range.HasLowerBound() || !Range.HasUpperBound())
	{
		UE_LOGFMT(LogAnimGenOffline, Error,
			"UAnimGenOfflineTrajectoryGenerator::CreateSplineOffsetKeyframes() - Range must have lower and upper bounds.");
		return false;
	}

	// Find the spline actor binding based on the spline component.
	const FGuid SplineBinding = FAnimGenOfflineHelpers::FindSplineBinding(MovieScene, SplineComponent);
	if (!SplineBinding.IsValid())
	{
		UE_LOGFMT(LogAnimGenOffline, Error, "UAnimGenOfflineTrajectoryGenerator::CreateSplineOffsetKeyframes() - Failed to find the spline");
		return false;
	}

	// Find, or create, the track that controls the spline offset.
	const FName SplinePropertyName = TEXT("CurrentPositionOnRail");
	UMovieSceneFloatTrack* FloatTrack = FAnimGenOfflineHelpers::FindOrCreateFloatTrack(MovieScene, SplineBinding, SplinePropertyName);
	check(FloatTrack);

	// Add a section to it if needed.
	UMovieSceneFloatSection* FloatSection = Cast<UMovieSceneFloatSection>(
		FAnimGenOfflineHelpers::FindActiveSectionAtFrame(FloatTrack, Range.GetLowerBoundValue()));
	if (!FloatSection)
	{
		FloatSection = Cast<UMovieSceneFloatSection>(FloatTrack->CreateNewSection());
		if (!ensure(FloatSection))
		{
			return false;
		}
		FloatTrack->UMovieSceneTrack::AddSection(*FloatSection);
	}
	FloatSection->SetRange(Range);

	// Add two keys, one at the start of the range and one at the end.
	FMovieSceneFloatChannel* FloatChannel = FloatSection->GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0);
	if (FloatChannel)
	{
		FloatChannel->Reset();

		const FFrameNumber KeyTime1 = Range.GetLowerBoundValue();
		TMovieSceneChannelData<FMovieSceneFloatValue> ChannelData = FloatChannel->GetData();
		ChannelData.AddKey(KeyTime1, FMovieSceneFloatValue(0.0f));

		const FFrameNumber KeyTime2 = Range.GetUpperBoundValue();
		ChannelData.AddKey(KeyTime2, FMovieSceneFloatValue(1.0f));
	}

	return true;
}

UMovieScene3DTransformSection* UAnimGenOfflineTrajectoryGenerator::CreateTrajectoryKeyframes(const UMovieScene* MovieScene,
                                                                                             UMovieScene3DTransformTrack& TransformTrack,
                                                                                             const TArray<FAnimGenOfflineTrajectoryKey>&
                                                                                             RootTransformKeys,
                                                                                             const TRange<FFrameNumber>& SectionRange,
                                                                                             bool bAutoDeleteExistingTransformSection)
{
	using namespace UE::AnimGenOffline;

	if (!MovieScene)
	{
		return nullptr;
	}

	if (SectionRange.IsDegenerate() || SectionRange.IsEmpty() || !SectionRange.HasLowerBound() || !SectionRange.HasUpperBound())
	{
		UE_LOGFMT(LogAnimGenOffline, Error,
			"UAnimGenOfflineTrajectoryGenerator::CreateTrajectoryKeyframes failed because the generator section isn't valid. Please make sure it is not empty and has lower and upper bounds.");
		return nullptr;
	}

	if (RootTransformKeys.IsEmpty())
	{
		return nullptr;
	}

	// If there are other transform sections, delete the one is active at the start time of the new range.
	// That way we basically replace it.
	if (bAutoDeleteExistingTransformSection && !TransformTrack.GetAllSections().IsEmpty())
	{
		UMovieSceneSection* ActiveSection = FAnimGenOfflineHelpers::FindActiveSectionAtFrame(&TransformTrack, SectionRange.GetLowerBoundValue());
		if (ActiveSection)
		{
			TransformTrack.UMovieSceneTrack::RemoveSection(*ActiveSection);
		}
	}

	// Create a new section that we store the keyframes in.
	UMovieScene3DTransformSection* TransformSection = CreateTransformSection(SectionRange, TransformTrack);
	if (!TransformSection)
	{
		return nullptr;
	}

	// Get the channels, which should be 9 double channels (posXYZ, rotXYZ, scaleXYZ).
	const TArrayView<FMovieSceneDoubleChannel*> Channels = TransformSection->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
	check(Channels.Num() == 9);

	const double SectionStartTimeInSeconds = MovieScene->GetTickResolution().AsSeconds(SectionRange.GetLowerBoundValue());

	const FRotator R0 = RootTransformKeys[0].Rotation.GetNormalized().Rotator();
	double AccumulatedRoll = R0.Roll;
	double AccumulatedPitch = R0.Pitch;
	double AccumulatedYaw = R0.Yaw;

	CreateKeyFrame(
		SectionRange.GetLowerBoundValue(),
		Channels,
		RootTransformKeys[0].Position,
		AccumulatedRoll,
		AccumulatedPitch,
		AccumulatedYaw);

	for (int32 KeyFrameIndex = 1; KeyFrameIndex < RootTransformKeys.Num(); KeyFrameIndex++)
	{
		const FFrameNumber FrameNumber = SecondsToFrame(MovieScene, RootTransformKeys[KeyFrameIndex].TimeInSeconds + SectionStartTimeInSeconds);

		// Handle wrapping by accumulating per-axis shortest deltas into continuous euler angles.
		const FRotator R = RootTransformKeys[KeyFrameIndex].Rotation.GetNormalized().Rotator();
		AccumulatedRoll += FMath::FindDeltaAngleDegrees(AccumulatedRoll, R.Roll);
		AccumulatedPitch += FMath::FindDeltaAngleDegrees(AccumulatedPitch, R.Pitch);
		AccumulatedYaw += FMath::FindDeltaAngleDegrees(AccumulatedYaw, R.Yaw);

		CreateKeyFrame(
			FrameNumber,
			Channels,
			RootTransformKeys[KeyFrameIndex].Position,
			AccumulatedRoll,
			AccumulatedPitch,
			AccumulatedYaw);
	}

	// Re-assert the requested range, since InitialPlacement may have moved the section while it was created.
	TransformSection->SetRange(SectionRange);

	return TransformSection;
}


int32 UAnimGenOfflineTrajectoryGenerator::CalcNumFramesNeeded(const UMovieScene* MovieScene, const TRange<FFrameNumber>& SectionRange,
                                                              const FFrameRate& TargetFrameRate)
{
	if (!MovieScene)
	{
		return 0;
	}

	if (SectionRange.IsDegenerate() || SectionRange.IsEmpty() || !SectionRange.HasLowerBound() || !SectionRange.HasUpperBound())
	{
		return 0;
	}

	const FFrameNumber StartFrameInTargetRate = FFrameRate::TransformTime(SectionRange.GetLowerBoundValue(), MovieScene->GetTickResolution(),
		TargetFrameRate).FloorToFrame();
	const FFrameNumber EndFrameInTargetRate = FFrameRate::TransformTime(SectionRange.GetUpperBoundValue(), MovieScene->GetTickResolution(),
		TargetFrameRate).CeilToFrame();
	const int32 NumFrames = EndFrameInTargetRate.Value - StartFrameInTargetRate.Value;
	return NumFrames;
}

FVector UAnimGenOfflineTrajectoryGenerator::GetDirectionVector(EAnimGenOfflineTrajectoryDirection Direction)
{
	switch (Direction)
	{
	case EAnimGenOfflineTrajectoryDirection::Forward: return FVector(0, 1, 0);
	case EAnimGenOfflineTrajectoryDirection::Backward: return FVector(0, -1, 0);
	case EAnimGenOfflineTrajectoryDirection::Left: return FVector(1, 0, 0);
	case EAnimGenOfflineTrajectoryDirection::Right: return FVector(-1, 0, 0);
	case EAnimGenOfflineTrajectoryDirection::ForwardRight: return FVector(-1, 1, 0).GetSafeNormal();
	case EAnimGenOfflineTrajectoryDirection::ForwardLeft: return FVector(1, 1, 0).GetSafeNormal();
	case EAnimGenOfflineTrajectoryDirection::BackwardRight: return FVector(-1, -1, 0).GetSafeNormal();
	case EAnimGenOfflineTrajectoryDirection::BackwardLeft: return FVector(1, -1, 0).GetSafeNormal();
	default:
		checkNoEntry();
		return FVector(0, 1, 0);
	}
}

#undef LOCTEXT_NAMESPACE
