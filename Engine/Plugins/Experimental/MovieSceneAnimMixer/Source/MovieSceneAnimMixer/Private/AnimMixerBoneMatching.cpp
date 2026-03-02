// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimMixerBoneMatching.h"

#include "AnimMixerBakeEvaluation.h"
#include "BoneIndices.h"
#include "EvaluationVM/KeyframeState.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneAnimationRotationUtils.h"
#include "MovieSceneAnimTransitionSectionBase.h"
#include "MovieSceneRootMotionSection.h"
#include "MovieSceneRootMotionTargetDecoration.h"
#include "MovieSceneSection.h"

namespace UE::MovieScene::AnimMixerBoneMatching
{

// Compute the match offset to apply to the section's root motion so that the
// matched bone aligns with the underlying pose.
//
// Both rotation and translation matching use the matched bone's component-space
// transform. The rotation checkboxes control which Euler axes of the bone's
// CS rotation are matched; the location checkboxes control which position axes
// are matched. The resulting delta is applied to the root, which cascades
// through the skeleton to move the bone into alignment.
static FTransform ComputeMatchOffset(
	const FTransform& UnderlyingBoneCS,
	const FTransform& SectionBoneCS,
	const FTransform& SectionRootCS,
	const FTransform& SectionBoneRelToRoot,
	const FMovieSceneBoneMatchData& Settings)
{
	// Selective rotation offset from the matched bone's CS rotation.
	// Applying DeltaRot to the root rotates the entire skeleton, so the bone's CS rotation changes by the same delta.
	const bool bAnyRotation = Settings.bMatchRotationX || Settings.bMatchRotationY || Settings.bMatchRotationZ;
	FQuat DeltaRot = FQuat::Identity;

	if (bAnyRotation)
	{
		ERotationOrder RotationOrder = FindBestRotationOrder(
			Settings.bMatchRotationX, Settings.bMatchRotationY, Settings.bMatchRotationZ);

		FQuat UnderlyingBoneQuat = UnderlyingBoneCS.GetRotation();
		FQuat SecBoneQuat = SectionBoneCS.GetRotation();
		UnderlyingBoneQuat.EnforceShortestArcWith(SecBoneQuat);

		FRotator UnderlyingBoneRot(FRotator::MakeFromEuler(EulerFromQuat(UnderlyingBoneQuat, RotationOrder)));
		FRotator SecBoneRot(FRotator::MakeFromEuler(EulerFromQuat(SecBoneQuat, RotationOrder)));
		SecBoneRot.SetClosestToMe(UnderlyingBoneRot);

		if (!Settings.bMatchRotationZ)
		{
			UnderlyingBoneRot.Yaw = SecBoneRot.Yaw;
		}
		if (!Settings.bMatchRotationY)
		{
			UnderlyingBoneRot.Pitch = SecBoneRot.Pitch;
		}
		if (!Settings.bMatchRotationX)
		{
			UnderlyingBoneRot.Roll = SecBoneRot.Roll;
		}

		FQuat AdjustedUnderlyingBoneQuat = QuatFromEuler(UnderlyingBoneRot.Euler(), RotationOrder);
		DeltaRot = SecBoneQuat.Inverse() * AdjustedUnderlyingBoneQuat;

		// The Euler round-trip can produce -Q instead of Q (quaternion double
		// cover). Both represent the same rotation, but negative W causes
		// FTransform to interpret it as a 180° flip. Enforce positive W.
		if (DeltaRot.W < 0.0)
		{
			DeltaRot = -DeltaRot;
		}
	}

	// Predict where the bone would be after applying just the rotation offset.
	// This accounts for how rotating the root moves attached bones.
	FQuat NewRootRot = SectionRootCS.GetRotation() * DeltaRot;
	FTransform RotatedRoot(NewRootRot, SectionRootCS.GetTranslation());
	RotatedRoot.SetScale3D(FVector::OneVector);
	FTransform PredictedBone = SectionBoneRelToRoot * RotatedRoot;

	// Translation delta from bone positions: how much to shift the root
	// so the bone reaches the underlying pose's position after the rotation.
	FVector TransDelta = UnderlyingBoneCS.GetTranslation() - PredictedBone.GetTranslation();

	if (!Settings.bMatchLocationX)
	{
		TransDelta.X = 0.0;
	}
	if (!Settings.bMatchLocationY)
	{
		TransDelta.Y = 0.0;
	}
	if (!Settings.bMatchLocationZ)
	{
		TransDelta.Z = 0.0;
	}

	// Build the desired new root and compute the offset from the section root.
	FTransform NewRoot(NewRootRot, SectionRootCS.GetTranslation() + TransDelta);
	NewRoot.SetScale3D(FVector::OneVector);

	return SectionRootCS.GetRelativeTransformReverse(NewRoot);
}

// Resolve the match time based on the MatchTimeMode and section boundaries.
static FFrameTime ResolveMatchTime(
	UMovieSceneSection* TargetSection,
	const FMovieSceneBoneMatchData& Settings,
	const FBoneMatchingContext& Context)
{
	switch (Settings.MatchTimeMode)
	{
	case EBoneMatchTimeMode::AtStartOfSelectedSection:
		if (TargetSection->HasStartFrame())
		{
			return FFrameTime(TargetSection->GetInclusiveStartFrame());
		}
		break;

	case EBoneMatchTimeMode::AtEndOfSelectedSection:
		if (TargetSection->HasEndFrame())
		{
			return FFrameTime(TargetSection->GetExclusiveEndFrame() - 1);
		}
		break;

	case EBoneMatchTimeMode::AtStartOfReferenceSection:
		if (UMovieSceneSection* Ref = Settings.ReferenceSection.Get())
		{
			if (Ref->HasStartFrame())
			{
				return FFrameTime(Ref->GetInclusiveStartFrame());
			}
		}
		break;

	case EBoneMatchTimeMode::AtEndOfReferenceSection:
		if (UMovieSceneSection* Ref = Settings.ReferenceSection.Get())
		{
			if (Ref->HasEndFrame())
			{
				return FFrameTime(Ref->GetExclusiveEndFrame() - 1);
			}
		}
		break;

	case EBoneMatchTimeMode::InBetween:
		if (UMovieSceneSection* Ref = Settings.ReferenceSection.Get())
		{
			// Use the midpoint between the target's start and the reference's end.
			FFrameNumber TargetStart = TargetSection->HasStartFrame() ? TargetSection->GetInclusiveStartFrame() : FFrameNumber(0);
			FFrameNumber RefEnd = Ref->HasEndFrame() ? Ref->GetExclusiveEndFrame() : TargetStart;

			return FFrameTime((TargetStart.Value + RefEnd.Value) / 2);
		}
		break;

	case EBoneMatchTimeMode::AtCurrentTime:
		return Context.CurrentTime;

	default:
		break;
	}

	// Fallback: use start of target section
	if (TargetSection->HasStartFrame())
	{
		return FFrameTime(TargetSection->GetInclusiveStartFrame());
	}
	return FFrameTime(0);
}

FTransform ExtractBoneComponentSpaceTransform(
	const UE::UAF::FKeyframeState* Keyframe,
	FName BoneName)
{
	if (!Keyframe || !Keyframe->IsValid() || BoneName.IsNone())
	{
		return FTransform::Identity;
	}

	FBoneIndexType BoneIndex = Keyframe->Pose.FindLODBoneIndexFromBoneName(BoneName);
	if (BoneIndex == INVALID_BONE_INDEX)
	{
		return FTransform::Identity;
	}

	// Walk up the parent chain, accumulating local transforms into component space.
	// CS(bone) = Local(bone) * Local(parent) * Local(grandparent) * ... * Local(root)
	FTransform ComponentSpace = (FTransform)Keyframe->Pose.LocalTransformsView[BoneIndex];

	FBoneIndexType ParentIndex = Keyframe->Pose.GetLODBoneParentIndex(BoneIndex);
	while (ParentIndex != INVALID_BONE_INDEX)
	{
		FTransform ParentLocal = (FTransform)Keyframe->Pose.LocalTransformsView[ParentIndex];
		ComponentSpace = ComponentSpace * ParentLocal;
		ParentIndex = Keyframe->Pose.GetLODBoneParentIndex(ParentIndex);
	}

	return ComponentSpace;
}

FMovieSceneBoneMatchData ComputeBoneMatch(
	UMovieSceneSection* TargetSection,
	const FMovieSceneBoneMatchData& Settings,
	const FBoneMatchingContext& Context)
{
	FMovieSceneBoneMatchData Result = Settings;
	Result.bIsValid = false;
	Result.bIsDirty = false;
	Result.MatchTransform = FTransform::Identity;

	if (!TargetSection || !Context.Linker || !Context.MixerTrack || Settings.BoneName.IsNone())
	{
		return Result;
	}

	FFrameTime MatchTime = ResolveMatchTime(TargetSection, Settings, Context);

	// Both evaluations skip root motion conversion so that RootMotionTransform
	// stays in animation space. The bone match offset is applied in animation
	// space (before world conversion) in the root motion conversion task.

	// Underlying pose: evaluate everything except the target section,
	// capped at the target's priority (row index).
	AnimMixerBakeEvaluation::FBakeFilter UnderlyingFilter;
	UnderlyingFilter.ExcludeSections.Add(FObjectKey(TargetSection));
	UnderlyingFilter.MaxPriority = TargetSection->GetRowIndex();
	UnderlyingFilter.bSkipRootMotionConversion = true;

	AnimMixerBakeEvaluation::FBakeResult UnderlyingResult =
		AnimMixerBakeEvaluation::EvaluateAtTime(
			Context.Linker, Context.InstanceHandle, Context.MixerTrack,
			MatchTime, UnderlyingFilter);

	// Root motion extraction zeroes the root bone in the pose and stores it
	// as RootMotionTransform. ExtractBoneComponentSpaceTransform walks from
	// the bone to root (which is Identity), giving the bone's transform
	// relative to root. Composing with RootMotionTransform gives full Component Space.
	FTransform UnderlyingBoneRelToRoot = ExtractBoneComponentSpaceTransform(UnderlyingResult.Keyframe.Get(), Settings.BoneName);
	UnderlyingBoneRelToRoot.NormalizeRotation();
	FTransform UnderlyingRootCS = UnderlyingResult.RootMotionTransform;
	UnderlyingRootCS.NormalizeRotation();

	// If the reference section has its own bone match, compose its
	// MatchTransform onto the underlying root so this section's match
	// sees the reference's actual matched position. If the reference
	// uses AccumulatedOffset, rebase the underlying root onto the
	// animation-space accumulated position instead.
	if (UMovieSceneSection* RefSection = Settings.ReferenceSection.Get())
	{
		if (UMovieSceneRootMotionSettingsDecoration* RefSettings = RefSection->FindDecoration<UMovieSceneRootMotionSettingsDecoration>())
		{
			if (RefSettings->HasBoneMatch())
			{
				FMovieSceneBoneMatchData RefMatch = RefSettings->GetBoneMatchData();
				if (RefMatch.bIsValid)
				{
					UnderlyingRootCS = UnderlyingRootCS * RefMatch.MatchTransform;
					UnderlyingRootCS.NormalizeRotation();
				}
			}
			else if (RefSettings->GetRootTransformMode() == EMovieSceneRootMotionTransformMode::AccumulatedOffset
				&& RefSettings->bInitialRootTransformValid
				&& RefSection->HasStartFrame())
			{
				UMovieSceneRootMotionTargetDecoration* TargetDecoration = Context.MixerTrack->FindDecoration<UMovieSceneRootMotionTargetDecoration>();
				if (TargetDecoration)
				{
					UMovieSceneRootMotionSection* RootMotionSection = TargetDecoration->GetRootMotionSection();
					if (RootMotionSection)
					{
						FTransform AnimSpaceOffset = RootMotionSection->GetAnimSpaceAccumulatedOffsetAt(FFrameTime(RefSection->GetInclusiveStartFrame()));
						FTransform Delta = RefSettings->InitialRootTransform.Inverse() * UnderlyingRootCS;
						UnderlyingRootCS = Delta * AnimSpaceOffset;
						UnderlyingRootCS.NormalizeRotation();
					}
				}
			}
		}
	}

	FTransform UnderlyingBoneCS = UnderlyingBoneRelToRoot * UnderlyingRootCS;

	// Target section pose: evaluate only the target section in isolation.
	AnimMixerBakeEvaluation::FBakeFilter SectionFilter;
	SectionFilter.IncludeOnlySections.Add(FObjectKey(TargetSection));
	SectionFilter.bSkipRootMotionConversion = true;

	AnimMixerBakeEvaluation::FBakeResult SectionResult =
		AnimMixerBakeEvaluation::EvaluateAtTime(
			Context.Linker, Context.InstanceHandle, Context.MixerTrack,
			MatchTime, SectionFilter);

	FTransform SectionBoneRelToRoot = ExtractBoneComponentSpaceTransform(SectionResult.Keyframe.Get(), Settings.BoneName);
	SectionBoneRelToRoot.NormalizeRotation();
	FTransform SectionRootCS = SectionResult.RootMotionTransform;
	SectionRootCS.NormalizeRotation();
	FTransform SectionBoneCS = SectionBoneRelToRoot * SectionRootCS;

	if (!UnderlyingResult.Keyframe || !SectionResult.Keyframe)
	{
		return Result;
	}

	Result.MatchTransform = ComputeMatchOffset(UnderlyingBoneCS, SectionBoneCS, SectionRootCS, SectionBoneRelToRoot, Settings);
	Result.bIsValid = true;
	Result.MatchTime = MatchTime.FloorToFrame();

	return Result;
}

void PropagateRematch(
	UMovieSceneSection* UpdatedSection,
	const FBoneMatchingContext& Context,
	TSet<UMovieSceneSection*>& Visited)
{
	UMovieSceneAnimationMixerTrack* MixerTrack = Context.MixerTrack;
	if (!MixerTrack)
	{
		return;
	}

	for (UMovieSceneSection* Other : MixerTrack->GetAllSections())
	{
		if (!Other || Other == UpdatedSection || Visited.Contains(Other))
		{
			continue;
		}
		if (Other->IsA<UMovieSceneAnimTransitionSectionBase>())
		{
			continue;
		}

		UMovieSceneRootMotionSettingsDecoration* Decoration = Other->FindDecoration<UMovieSceneRootMotionSettingsDecoration>();
		if (!Decoration || !Decoration->HasBoneMatch())
		{
			continue;
		}

		TMovieSceneChannelData<FMovieSceneBoneMatchData> Data = Decoration->BoneMatchChannel.GetData();
		TArrayView<FMovieSceneBoneMatchData> Values = Data.GetValues();
		TArrayView<const FFrameNumber> Times = Data.GetTimes();
		if (Values.Num() == 0 || Times.Num() == 0)
		{
			continue;
		}

		FMovieSceneBoneMatchData& KeyValue = Values[0];
		if (KeyValue.ReferenceSection.Get() != UpdatedSection)
		{
			continue;
		}

		Visited.Add(Other);

		const FFrameNumber KeyTime = Times[0];

		// Key must be within the overlap of the target and reference sections
		TRange<FFrameNumber> Overlap = TRange<FFrameNumber>::Intersection(Other->GetRange(), UpdatedSection->GetRange());
		if (Overlap.IsEmpty() || !Overlap.Contains(KeyTime))
		{
			KeyValue.bIsValid = false;
			KeyValue.bIsDirty = true;
			continue;
		}

		FBoneMatchingContext ChainContext = Context;
		ChainContext.CurrentTime = FFrameTime(KeyTime);

		FMovieSceneBoneMatchData Result = ComputeBoneMatch(Other, KeyValue, ChainContext);
		KeyValue = Result;

		if (Result.bIsValid)
		{
			PropagateRematch(Other, Context, Visited);
		}
	}
}

} // namespace UE::MovieScene::AnimMixerBoneMatching
