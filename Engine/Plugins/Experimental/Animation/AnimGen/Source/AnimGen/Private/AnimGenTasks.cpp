// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenTasks.h"

#include "Animation/AnimTrace.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/KeyframeState.h"

#include "Animation/AnimRootMotionProvider.h"
#include "Animation/AnimCurveUtils.h"

#include "AnimDatabasePose.h"
#include "AnimDatabaseFrameAttribute.h"
#include "AnimGenLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimGenTasks)

FAnimGenPushPoseFromPoseState FAnimGenPushPoseFromPoseState::Make(
	const FAnimDatabasePoseState& PoseState, 
	const TArrayView<const FName> CurveAttributes,
	const TArrayView<const FName> AttributeNames,
	const TArrayView<const FName> BoneNames)
{
	FAnimGenPushPoseFromPoseState Task;
	Task.PoseState = PoseState;
	Task.CurveAttributes = CurveAttributes;
	Task.AttributeNames = AttributeNames;
	Task.BoneNames = BoneNames;
	return Task;
}

void FAnimGenPushPoseFromPoseState::Execute(UE::UAF::FEvaluationVM& VM) const
{
	using namespace UE::UAF;

	FKeyframeState KeyFrame = VM.MakeReferenceKeyframe(false);

	if (!PoseState.IsValid() || PoseState.CurrPoseData->GetFrameNum() != 1)
	{
		VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(KeyFrame));
		return;
	}

	const int32 LODBoneNum = KeyFrame.Pose.GetNumBones();
	const int32 PoseStateBoneNum = PoseState.CurrPoseData->GetBoneNum();

	for (FBoneIndexType LODBoneIdx = 0; LODBoneIdx < LODBoneNum; LODBoneIdx++)
	{
		// Get the Skeleton bone associated with each LOD Bone
		const FBoneIndexType SkeletonBoneIdx = KeyFrame.Pose.GetLODBoneIndexToSkeletonBoneIndexMap()[LODBoneIdx];

		if (SkeletonBoneIdx != INVALID_BONE_INDEX)
		{
			// Find the AutoEncoder bone index associated with the skeleton bone
			const int32 AutoEncoderBoneIdx = BoneNames.Find(KeyFrame.Pose.GetSkeletonAsset()->GetReferenceSkeleton().GetBoneName(SkeletonBoneIdx));

			if (AutoEncoderBoneIdx != INDEX_NONE)
			{
				check(AutoEncoderBoneIdx >= 0 && AutoEncoderBoneIdx < PoseStateBoneNum);
				KeyFrame.Pose.LocalTransformsView.Translations[LODBoneIdx] = (FVector)PoseState.CurrPoseData->LocalBoneData.BoneLocations[0][AutoEncoderBoneIdx];
				KeyFrame.Pose.LocalTransformsView.Rotations[LODBoneIdx] = ((FQuat)PoseState.CurrPoseData->LocalBoneData.BoneRotations[0][AutoEncoderBoneIdx]).GetNormalized();
				KeyFrame.Pose.LocalTransformsView.Scales3D[LODBoneIdx] = (FVector)PoseState.CurrPoseData->LocalBoneData.BoneScales[0][AutoEncoderBoneIdx];
			}
		}
	}

	// Write Curves

	TArray<TTuple<FName, float>, TInlineAllocator<32>> OutputCurves;
	OutputCurves.Reserve(CurveAttributes.Num());

	for (const FName& CurveAttribute : CurveAttributes)
	{
		const int32 AttributeIdx = AttributeNames.Find(CurveAttribute);

		if (AttributeIdx == INDEX_NONE) { continue; }
		if (AttributeIdx < 0 || AttributeIdx >= PoseState.CurrPoseData->AttributeData.GetAttributeNum()) { continue; }
		if (PoseState.CurrPoseData->AttributeData.GetAttributeType(AttributeIdx) != EAnimDatabaseAttributeType::Float) { continue; }
		if (PoseState.CurrPoseData->AttributeData.GetAttributeActive(0, AttributeIdx))
		{
			const float CurveValue = PoseState.CurrPoseData->AttributeData.GetFloat(0, AttributeIdx);
			OutputCurves.Add({ CurveAttribute, CurveValue });
		}
	}

	UE::Anim::FCurveUtils::BuildUnsorted(KeyFrame.Curves, OutputCurves);

	// Write Root Motion Attribute

	if (const UE::Anim::IAnimRootMotionProvider* RootMotionProvider = UE::Anim::IAnimRootMotionProvider::Get())
	{
		const FVector3f LocalRootLinearVelocity = PoseState.CurrPoseData->RootData.RootRotations[0].UnrotateVector(
			PoseState.CurrPoseData->RootData.RootLinearVelocities[0]);

		const FVector3f LocalRootAngularVelocity = PoseState.CurrPoseData->RootData.RootRotations[0].UnrotateVector(
			PoseState.CurrPoseData->RootData.RootAngularVelocities[0]);

		const FTransform RootMotionDelta = FTransform(
			FQuat::MakeFromRotationVector(PoseState.DeltaTime * (FVector)LocalRootAngularVelocity),
			PoseState.DeltaTime * (FVector)LocalRootLinearVelocity);

		RootMotionProvider->SetRootMotion(RootMotionDelta, KeyFrame.Attributes);
	}

	VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(KeyFrame));
}