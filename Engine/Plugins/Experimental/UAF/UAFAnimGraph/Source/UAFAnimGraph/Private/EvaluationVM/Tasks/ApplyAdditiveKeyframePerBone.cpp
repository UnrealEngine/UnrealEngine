// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationVM/Tasks/ApplyAdditiveKeyframePerBone.h"

#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/KeyframeState.h"
#include "TransformArrayOperations.h"
#include "Animation/AnimationAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ApplyAdditiveKeyframePerBone)

FUAFApplyAdditiveKeyframePerBoneTask FUAFApplyAdditiveKeyframePerBoneTask::Make(const float BlendWeight, const FBlendSampleData& BlendData, bool bPerBoneDataUsesSkeletonIndex)
{
	FUAFApplyAdditiveKeyframePerBoneTask Task;
	Task.BlendData = &BlendData;
	Task.BlendWeight = BlendWeight;
	Task.bPerBoneDataUsesSkeletonIndex = bPerBoneDataUsesSkeletonIndex;
	return Task;
}

FUAFApplyAdditiveKeyframePerBoneTask FUAFApplyAdditiveKeyframePerBoneTask::Make(const FName& AlphaSourceCurveName, const int8 AlphaCurveInputIndex, TFunction<float(float)> InputScaleBiasClampFn, const FBlendSampleData& BlendData, bool bPerBoneDataUsesSkeletonIndex)
{
	FUAFApplyAdditiveKeyframePerBoneTask Task;
	Task.AlphaSourceCurveName = AlphaSourceCurveName;
	Task.AlphaCurveInputIndex = AlphaCurveInputIndex;
	Task.InputScaleBiasClampFn = MoveTemp(InputScaleBiasClampFn);
	Task.BlendData = &BlendData;
	Task.bPerBoneDataUsesSkeletonIndex = bPerBoneDataUsesSkeletonIndex;
	return Task;
}

void FUAFApplyAdditiveKeyframePerBoneTask::Execute(UE::UAF::FEvaluationVM& VM) const
{
	using namespace UE::UAF;

	if (BlendData == nullptr || BlendData->PerBoneBlendData.Num() == 0)
	{
		// If we do not have any or enough blend data revert to a full pose additive application
		Super::Execute(VM);
		return;
	}

	if (VM.GetContext().IsValid())
	{
		// TODO: Implement with new attribute runtime
		TUniquePtr<FAttributeCollection> DiscardedCollection;
		(void)VM.PopValue(ATTRIBUTE_STACK_NAME, DiscardedCollection);
		return;
	}

	// Pop our top two poses, the top one being the additive pose and the second one the base
	TUniquePtr<FKeyframeState> AdditiveKeyframe;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, AdditiveKeyframe))
	{
		// We have no inputs, nothing to do
		return;
	}

	TUniquePtr<FKeyframeState> BaseKeyframe;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, BaseKeyframe))
	{
		// We have a single input, discard it since it must be the additive pose, either way something went wrong
		// Push the reference pose since we'll expect a non-additive pose
		VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(VM.MakeReferenceKeyframe(false)));
		UE_LOG(LogAnimation, Warning, TEXT("FUAFApplyAdditiveKeyframePerBoneTask::Execute: Could not apply additive keyframe - only a single input was provided. Pushing a ref pose instead."));
		return;
	}

	if (!AdditiveKeyframe->Pose.IsAdditive())
	{
		// Additive must be additive type, push reference pose if not the case
		VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(VM.MakeReferenceKeyframe(false)));
		UE_LOG(LogAnimation, Warning, TEXT("FUAFApplyAdditiveKeyframePerBoneTask::Execute: Could not apply additive keyframe - The expected additive pose was not of an additive type. Pushing a ref pose instead."));
		return;
	}

	const float AdditiveWeight = GetInterpolationAlpha(BaseKeyframe.Get(), AdditiveKeyframe.Get());

	const TArrayView<const FBoneIndexType> LODBoneIndexToSkeletonBoneIndexMap = BaseKeyframe->Pose.GetLODBoneIndexToSkeletonBoneIndexMap();
	const int32 NumLODBones = LODBoneIndexToSkeletonBoneIndexMap.Num();

	TArray<int32> LODBoneIndexToWeightIndexMap;
	LODBoneIndexToWeightIndexMap.AddUninitialized(NumLODBones);

	for (int32 LODBoneIndex = 0; LODBoneIndex < NumLODBones; ++LODBoneIndex)
	{
		if (bPerBoneDataUsesSkeletonIndex)
		{
			const FSkeletonPoseBoneIndex TargetSkeletonBoneIndex(LODBoneIndexToSkeletonBoneIndexMap[LODBoneIndex]);
			LODBoneIndexToWeightIndexMap[LODBoneIndex] = TargetSkeletonBoneIndex.GetInt();
		}
		else
		{
			LODBoneIndexToWeightIndexMap[LODBoneIndex] = LODBoneIndex;
		}
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Bones))
	{
		check(BaseKeyframe->Pose.GetNumBones() == AdditiveKeyframe->Pose.GetNumBones());

		const FTransformArrayView BaseTransformsView = BaseKeyframe->Pose.LocalTransforms.GetView();

		if (AdditiveKeyframe->Pose.IsMeshSpaceAdditive())
		{
			BlendWithIdentityAndAccumulatePerBoneWeightMesh(
				BaseTransformsView, AdditiveKeyframe->Pose.LocalTransforms.GetConstView(),
				AdditiveKeyframe->Pose.GetLODBoneIndexToParentLODBoneIndexMap(), LODBoneIndexToWeightIndexMap, BlendData->PerBoneBlendData, AdditiveWeight);
		}
		else
		{
			BlendWithIdentityAndAccumulatePerBoneWeight(BaseTransformsView, AdditiveKeyframe->Pose.LocalTransforms.GetConstView(), LODBoneIndexToWeightIndexMap, BlendData->PerBoneBlendData, AdditiveWeight);
		}

		NormalizeRotations(BaseTransformsView);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Curves))
	{
		BaseKeyframe->Curves.Accumulate(AdditiveKeyframe->Curves, AdditiveWeight);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes))
	{
		UE::Anim::Attributes::AccumulateAttributes(AdditiveKeyframe->Attributes, BaseKeyframe->Attributes, AdditiveWeight, AAT_None);
	}

	VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(BaseKeyframe));
}
