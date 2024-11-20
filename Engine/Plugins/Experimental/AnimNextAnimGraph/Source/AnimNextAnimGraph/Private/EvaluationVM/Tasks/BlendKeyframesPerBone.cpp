// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationVM/Tasks/BlendKeyframesPerBone.h"

#include "AnimationRuntime.h"
#include "Animation/AnimCurveUtils.h"
#include "Animation/AttributeTypes.h"
#include "Animation/BlendProfile.h"
#include "Animation/SkeletonRemapping.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/KeyframeState.h"
#include "TransformArrayOperations.h"

FAnimNextBlendOverwriteKeyframePerBoneWithScaleTask FAnimNextBlendOverwriteKeyframePerBoneWithScaleTask::Make(TWeakObjectPtr<const UBlendProfile> BlendProfile, const FBlendSampleData& BlendData, float ScaleFactor)
{
	FAnimNextBlendOverwriteKeyframePerBoneWithScaleTask Task;
	Task.BlendProfile = BlendProfile.Get();
	Task.SourceSkeleton = BlendProfile->OwningSkeleton;
	Task.BlendData = &BlendData;
	Task.ScaleFactor = ScaleFactor;

	return Task;
}

FAnimNextBlendOverwriteKeyframePerBoneWithScaleTask FAnimNextBlendOverwriteKeyframePerBoneWithScaleTask::Make(const IInterpolationIndexProvider* BlendProfile, const USkeleton* Skeleton, const FBlendSampleData& BlendData, float ScaleFactor)
{
	FAnimNextBlendOverwriteKeyframePerBoneWithScaleTask Task;
	Task.BlendProfile = BlendProfile;
	Task.SourceSkeleton = Skeleton;
	Task.BlendData = &BlendData;
	Task.ScaleFactor = ScaleFactor;

	return Task;
}

void FAnimNextBlendOverwriteKeyframePerBoneWithScaleTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;

	const IInterpolationIndexProvider* BlendProfilePtr = BlendProfile;
	if (BlendProfilePtr == nullptr)
	{
		// If we don't have a blend profile, we blend the whole pose
		Super::Execute(VM);
		return;
	}

	TUniquePtr<FKeyframeState> Keyframe;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, Keyframe))
	{
		// We have no inputs, nothing to do
		return;
	}

	const USkeleton* TargetSkeleton = Keyframe->Pose.GetSkeletonAsset();
	TSharedPtr<IInterpolationIndexProvider::FPerBoneInterpolationData> Data = BlendProfilePtr->GetPerBoneInterpolationData(TargetSkeleton);

	const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton);

	const TArrayView<const FBoneIndexType> LODBoneIndexToSkeletonBoneIndexMap = Keyframe->Pose.GetLODBoneIndexToSkeletonBoneIndexMap();
	const int32 NumLODBones = LODBoneIndexToSkeletonBoneIndexMap.Num();

	TArray<int32> LODBoneIndexToWeightIndexMap;
	LODBoneIndexToWeightIndexMap.AddUninitialized(NumLODBones);

	if (SkeletonRemapping.IsValid())
	{
		for (int32 LODBoneIndex = 0; LODBoneIndex < NumLODBones; ++LODBoneIndex)
		{
			const FSkeletonPoseBoneIndex TargetSkeletonBoneIndex(LODBoneIndexToSkeletonBoneIndexMap[LODBoneIndex]);
			const FSkeletonPoseBoneIndex SourceSkeletonBoneIndex(SkeletonRemapping.GetSourceSkeletonBoneIndex(TargetSkeletonBoneIndex.GetInt()));
			LODBoneIndexToWeightIndexMap[LODBoneIndex] = SourceSkeletonBoneIndex.IsValid() ? BlendProfilePtr->GetPerBoneInterpolationIndex(SourceSkeletonBoneIndex, TargetSkeleton, Data.Get()) : INDEX_NONE;
		}
	}
	else
	{
		for (int32 LODBoneIndex = 0; LODBoneIndex < NumLODBones; ++LODBoneIndex)
		{
			const FSkeletonPoseBoneIndex SkeletonBoneIndex(LODBoneIndexToSkeletonBoneIndexMap[LODBoneIndex]);
			LODBoneIndexToWeightIndexMap[LODBoneIndex] = BlendProfilePtr->GetPerBoneInterpolationIndex(SkeletonBoneIndex, TargetSkeleton, Data.Get());
		}
	}

	const float BlendWeight = BlendData->GetClampedWeight();

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Bones))
	{
		BlendOverwritePerBoneWithScale(
			Keyframe->Pose.LocalTransforms.GetView(), Keyframe->Pose.LocalTransforms.GetConstView(),
			LODBoneIndexToWeightIndexMap, BlendData->PerBoneBlendData, BlendWeight);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Curves))
	{
		// Curves cannot override in place
		FBlendedCurve Result;
		Result.Override(Keyframe->Curves, BlendWeight);

		Keyframe->Curves = MoveTemp(Result);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes))
	{
		UE::Anim::Attributes::BlendAttributesPerBone({ Keyframe->Attributes }, { LODBoneIndexToWeightIndexMap }, { *BlendData }, { 0 }, { Keyframe->Attributes });
	}

	VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(Keyframe));
}

FAnimNextBlendAddKeyframePerBoneWithScaleTask FAnimNextBlendAddKeyframePerBoneWithScaleTask::Make(TWeakObjectPtr<const UBlendProfile> BlendProfile, const FBlendSampleData& BlendDataA, const FBlendSampleData& BlendDataB, float ScaleFactor)
{
	FAnimNextBlendAddKeyframePerBoneWithScaleTask Task;
	Task.BlendProfile = BlendProfile;
	Task.BlendDataA = &BlendDataA;
	Task.BlendDataB = &BlendDataB;
	Task.ScaleFactor = ScaleFactor;

	return Task;
}

void FAnimNextBlendAddKeyframePerBoneWithScaleTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;

	const UBlendProfile* BlendProfilePtr = BlendProfile.Get();
	if (BlendProfilePtr == nullptr)
	{
		// If we don't have a blend profile, we blend the whole pose
		Super::Execute(VM);
		return;
	}

	// Pop our top two poses, we'll re-use the top keyframe for our result

	TUniquePtr<FKeyframeState> KeyframeB;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, KeyframeB))
	{
		// We have no inputs, nothing to do
		return;
	}

	TUniquePtr<FKeyframeState> KeyframeA;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, KeyframeA))
	{
		// We have a single input, leave it on top of the stack
		VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(KeyframeB));
		return;
	}

	const USkeleton* TargetSkeleton = KeyframeB->Pose.GetSkeletonAsset();
	TSharedPtr<IInterpolationIndexProvider::FPerBoneInterpolationData> Data = BlendProfilePtr->GetPerBoneInterpolationData(TargetSkeleton);

	const USkeleton* SourceSkeleton = BlendProfilePtr->OwningSkeleton;
	const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton);

	const TArrayView<const FBoneIndexType> LODBoneIndexToSkeletonBoneIndexMap = KeyframeB->Pose.GetLODBoneIndexToSkeletonBoneIndexMap();
	const int32 NumLODBones = LODBoneIndexToSkeletonBoneIndexMap.Num();

	TArray<int32> LODBoneIndexToWeightIndexMap;
	LODBoneIndexToWeightIndexMap.AddUninitialized(NumLODBones);

	if (SkeletonRemapping.IsValid())
	{
		for (int32 LODBoneIndex = 0; LODBoneIndex < NumLODBones; ++LODBoneIndex)
		{
			const FSkeletonPoseBoneIndex TargetSkeletonBoneIndex(LODBoneIndexToSkeletonBoneIndexMap[LODBoneIndex]);
			const FSkeletonPoseBoneIndex SourceSkeletonBoneIndex(SkeletonRemapping.GetSourceSkeletonBoneIndex(TargetSkeletonBoneIndex.GetInt()));
			LODBoneIndexToWeightIndexMap[LODBoneIndex] = SourceSkeletonBoneIndex.IsValid() ? BlendProfilePtr->GetPerBoneInterpolationIndex(SourceSkeletonBoneIndex, TargetSkeleton, Data.Get()) : INDEX_NONE;
		}
	}
	else
	{
		for (int32 LODBoneIndex = 0; LODBoneIndex < NumLODBones; ++LODBoneIndex)
		{
			const FSkeletonPoseBoneIndex SkeletonBoneIndex(LODBoneIndexToSkeletonBoneIndexMap[LODBoneIndex]);
			LODBoneIndexToWeightIndexMap[LODBoneIndex] = BlendProfilePtr->GetPerBoneInterpolationIndex(SkeletonBoneIndex, TargetSkeleton, Data.Get());
		}
	}

	const float BlendWeightA = BlendDataA->GetClampedWeight();

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Bones))
	{
		check(KeyframeA->Pose.GetNumBones() == KeyframeB->Pose.GetNumBones());

		BlendAddPerBoneWithScale(
			KeyframeB->Pose.LocalTransforms.GetView(), KeyframeA->Pose.LocalTransforms.GetConstView(),
			LODBoneIndexToWeightIndexMap, BlendDataA->PerBoneBlendData, BlendWeightA);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Curves))
	{
		KeyframeB->Curves.Accumulate(KeyframeA->Curves, BlendWeightA);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes))
	{
		// TODO: Might need to be revisited, might not work as intended
		UE::Anim::Attributes::BlendAttributesPerBone(
			{ KeyframeA->Attributes, KeyframeB->Attributes },
			{ LODBoneIndexToWeightIndexMap },
			{ *BlendDataA, *BlendDataB },
			{ 0, 1 },
			{ KeyframeA->Attributes });
	}

	VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(KeyframeB));
}

FAnimNextBlendKeyframePerBoneWithScaleTask FAnimNextBlendKeyframePerBoneWithScaleTask::Make(TSharedPtr<IInterpolationIndexProvider> BlendProfile, const USkeleton* Skeleton, const TArray<float>& BoneMaskWeights, const UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement>& CurveMaskWeights, const TArray<FNamedFloat>& AttributeMaskWeights, float ScaleFactor)
{
	FAnimNextBlendKeyframePerBoneWithScaleTask Task;
	Task.BlendProfile = BlendProfile;
	Task.SourceSkeleton = Skeleton;
	Task.BoneMaskWeights = BoneMaskWeights;
	Task.CurveMaskWeights = CurveMaskWeights;
	Task.AttributeMaskWeights = AttributeMaskWeights;
	Task.ScaleFactor = ScaleFactor;

	return Task;
}

void FAnimNextBlendKeyframePerBoneWithScaleTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;

	if (BlendProfile == nullptr)
	{
		// If we don't have a blend profile, we blend the whole pose
		Super::Execute(VM);
		return;
	}

	// Pop our top two poses, we'll re-use the top keyframe for our result

	TUniquePtr<FKeyframeState> KeyframeB;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, KeyframeB))
	{
		// We have no inputs, nothing to do
		return;
	}

	TUniquePtr<FKeyframeState> KeyframeA;
	if (!VM.PopValue(KEYFRAME_STACK_NAME, KeyframeA))
	{
		// We have a single input, leave it on top of the stack
		VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(KeyframeB));
		return;
	}

	const USkeleton* TargetSkeleton = KeyframeB->Pose.GetSkeletonAsset();
	TSharedPtr<IInterpolationIndexProvider::FPerBoneInterpolationData> Data = BlendProfile->GetPerBoneInterpolationData(TargetSkeleton);

	const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton);

	const TArrayView<const FBoneIndexType> LODBoneIndexToSkeletonBoneIndexMap = KeyframeB->Pose.GetLODBoneIndexToSkeletonBoneIndexMap();
	const int32 NumLODBones = LODBoneIndexToSkeletonBoneIndexMap.Num();

	TArray<int32, TMemStackAllocator<>> LODBoneIndexToWeightIndexMap;
	LODBoneIndexToWeightIndexMap.AddUninitialized(NumLODBones);

	if (SkeletonRemapping.IsValid())
	{
		for (int32 LODBoneIndex = 0; LODBoneIndex < NumLODBones; ++LODBoneIndex)
		{
			const FSkeletonPoseBoneIndex TargetSkeletonBoneIndex(LODBoneIndexToSkeletonBoneIndexMap[LODBoneIndex]);
			const FSkeletonPoseBoneIndex SourceSkeletonBoneIndex(SkeletonRemapping.GetSourceSkeletonBoneIndex(TargetSkeletonBoneIndex.GetInt()));
			LODBoneIndexToWeightIndexMap[LODBoneIndex] = SourceSkeletonBoneIndex.IsValid() ? BlendProfile->GetPerBoneInterpolationIndex(SourceSkeletonBoneIndex, TargetSkeleton, Data.Get()) : INDEX_NONE;
		}
	}
	else
	{
		for (int32 LODBoneIndex = 0; LODBoneIndex < NumLODBones; ++LODBoneIndex)
		{
			const FSkeletonPoseBoneIndex SkeletonBoneIndex(LODBoneIndexToSkeletonBoneIndexMap[LODBoneIndex]);
			LODBoneIndexToWeightIndexMap[LODBoneIndex] = BlendProfile->GetPerBoneInterpolationIndex(SkeletonBoneIndex, TargetSkeleton, Data.Get());
		}
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Bones))
	{
		check(KeyframeA->Pose.GetNumBones() == KeyframeB->Pose.GetNumBones());

		BlendOverwritePerBoneWithScale(
			KeyframeA->Pose.LocalTransforms.GetView(), KeyframeA->Pose.LocalTransforms.GetConstView(),
			LODBoneIndexToWeightIndexMap, BoneMaskWeights, 1.0f, true);

		BlendAddPerBoneWithScale(
			KeyframeA->Pose.LocalTransforms.GetView(), KeyframeB->Pose.LocalTransforms.GetConstView(),
			LODBoneIndexToWeightIndexMap, BoneMaskWeights, ScaleFactor);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Curves))
	{
		FBlendedCurve& OutCurve = KeyframeA->Curves;
		FBlendedCurve& TargetCurve = KeyframeB->Curves;

		if (FAnimWeight::IsRelevant(ScaleFactor))
		{
			FBlendedCurve FilteredCurves;

			// Multiply per-curve blend weights by matching blend pose curves
			UE::Anim::FNamedValueArrayUtils::Intersection(
				TargetCurve,
				CurveMaskWeights,
				[this, &FilteredCurves](const UE::Anim::FCurveElement& InBlendElement, const UE::Anim::FCurveElement& InMaskElement) mutable
				{
					FilteredCurves.Add(InBlendElement.Name, InBlendElement.Value * InMaskElement.Value);
				});

			// Override blend curve values with premultipled curves
			TargetCurve.Combine(FilteredCurves);

			// Remove curves that have been filtered by the mask, curves with no mask value defined remain, even with 0.0 value
			UE::Anim::FNamedValueArrayUtils::RemoveByPredicate(
				TargetCurve,
				CurveMaskWeights,
				[](const UE::Anim::FCurveElement& InBaseElement, const UE::Anim::FCurveElement& InMaskElement)
				{
					const bool bKeep = InMaskElement.Value == 0.0;
					return bKeep;
				}
			);

			// Combine base and filtered pre-multiplied blend curves
			UE::Anim::FNamedValueArrayUtils::Union(
				OutCurve,
				TargetCurve,
				[this](UE::Anim::FCurveElement& InOutBaseElement, const UE::Anim::FCurveElement& InBlendElement, UE::Anim::ENamedValueUnionFlags InFlags)
				{
					InOutBaseElement.Value = FMath::Lerp(InOutBaseElement.Value, InBlendElement.Value, ScaleFactor);
					InOutBaseElement.Flags |= InBlendElement.Flags;
				});
		}
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes))
	{
		using namespace UE::Anim;

		FStackAttributeContainer& BaseAttributes = KeyframeA->Attributes;
		FStackAttributeContainer& BlendAttributes = KeyframeB->Attributes;

		// Premultiply masked blend attributes
		const TArray<TWeakObjectPtr<UScriptStruct>>& BlendUniqueTypes = BlendAttributes.GetUniqueTypes();

		//CachedAttributeMaskWeights.ForEachElement([&BlendUniqueTypes, &BlendAttributes](const FNamedFloat& AttributeMask)
		for (const FNamedFloat& AttributeMask : AttributeMaskWeights)
		{
			for (int32 BlendUniqueTypeIndex = 0; BlendUniqueTypeIndex < BlendUniqueTypes.Num(); ++BlendUniqueTypeIndex)
			{
				const TArray<FAttributeId>& TypedAttributeIdentifiers = BlendAttributes.GetKeys(BlendUniqueTypeIndex);
				const TArray<UE::Anim::TWrappedAttribute<FAnimStackAllocator>>& TypedAttributeValues = BlendAttributes.GetValues(BlendUniqueTypeIndex);

				const TWeakObjectPtr<UScriptStruct> AttributeType = BlendUniqueTypes[BlendUniqueTypeIndex];
				const IAttributeBlendOperator* Operator = UE::Anim::AttributeTypes::GetTypeOperator(AttributeType);

				TWrappedAttribute<FAnimStackAllocator> DefaultData;
				AttributeType->InitializeStruct(DefaultData.GetPtr<void>());

				const int32 AttributeIndex = TypedAttributeIdentifiers.IndexOfByPredicate([&AttributeMask](const FAttributeId& InAttribute)
					{
						return InAttribute.GetName() == AttributeMask.Name;
					});

				if (AttributeIndex != INDEX_NONE)
				{
					const FAttributeId& AttributeId = TypedAttributeIdentifiers[AttributeIndex];

					if (AttributeMask.Value == 0.0f)
					{
						BlendAttributes.Remove(AttributeType.Get(), AttributeId);
					}
					else
					{
						uint8* Value = BlendAttributes.Find(AttributeType.Get(), AttributeId);
						check(Value != nullptr);

						Operator->Interpolate(DefaultData.GetPtr<void>(), Value, AttributeMask.Value, Value);
					}
					break;
				}
			}
		}

		const TArray<const UE::Anim::FStackAttributeContainer> SourceAttributes{ BaseAttributes, BlendAttributes };
		const TArray<const float> SourceWeights{ 1.0f - ScaleFactor, ScaleFactor };
		static const TArray<const int32> WeightView{ 0, 1 };

		UE::Anim::Attributes::BlendAttributes(SourceAttributes, SourceWeights, WeightView, BaseAttributes);
	}

	VM.PushValue(KEYFRAME_STACK_NAME, MoveTemp(KeyframeA));
}