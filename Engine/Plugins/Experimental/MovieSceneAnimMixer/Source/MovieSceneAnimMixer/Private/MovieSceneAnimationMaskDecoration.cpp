// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimationMaskDecoration.h"

#include "MovieScene.h"
#include "MovieSceneAnimMixerMaskSection.h"
#include "MovieSceneAnimationMixerLayer.h"
#include "EvaluationVM/Tasks/BlendKeyframesPerBone.h"

TSharedPtr<FAnimNextEvaluationTask> FMovieSceneMaskBlendProvider::GetBlendTask()
{
	BlendTask = nullptr;
	if (AccumulationBoneWeights.IsEmpty())
	{
		ResetAccumulationData();
		return BlendTask;
	}

	// Curve data needs to be re-allocated due to the nature of TNamedValueArray.
	// @TODO This may be optimized by checking if the data has changed, and not emptying the weights if it hasn't, which should be the case more often than not.
	TaskCurveWeights.Empty();
	TaskAttributeWeights.Reset();
	TaskBoneWeights.Reset();

	// Second pass of calculating bone weights. Previously the damping values were accumulated, but they need to be inverted to get the weight again.
	for (int32 WeightIndex = 0; WeightIndex < AccumulationBoneWeights.Num(); ++WeightIndex)
	{
		// Final Weight = 1.0f - Accumulated Damping Values. 
		TaskBoneWeights.Add(1.0f - AccumulationBoneWeights[WeightIndex]);
	}

	for (const TTuple<UE::Anim::FAttributeId, float> CurrentAttributeWeight : AttributeWeightsMap)
	{
		TaskAttributeWeights.Add(FBlendProfileStandaloneCachedData::FMaskedAttributeWeight(CurrentAttributeWeight.Key, 1.0 - CurrentAttributeWeight.Value));
	}

	for (const TTuple<FName, float> CurrentCurveWeight : CurveWeightsMap)
	{
		TaskCurveWeights.Add(UE::Anim::FCurveElement(CurrentCurveWeight.Key, 1.0 - CurrentCurveWeight.Value));
	}

	BlendTask = MakeShared<FAnimNextBlendKeyframePerBoneWithScaleTask>(
	FAnimNextBlendKeyframePerBoneWithScaleTask::Make(MaskSkeleton.Get(), &TaskBoneWeights,
	&TaskCurveWeights, &TaskAttributeWeights, 1.0f));

	ResetAccumulationData();
	return BlendTask;
}

void FMovieSceneMaskBlendProvider::RegisterTaskData(const TInstancedStruct<FMovieSceneAnimMixerBlendProviderData>& InData, const double Weight)
{
	if (const FMovieSceneMaskBlendProviderData* MaskData = InData.GetPtr<FMovieSceneMaskBlendProviderData>())
	{
		if (MaskData->BlendMask.IsValid())
		{
			RegisterMaskAndWeight(MaskData->BlendMask.Get(), Weight);
		}
	}
}

void FMovieSceneMaskBlendProvider::RegisterMaskAndWeight(TObjectPtr<UUAFBlendMask> BlendMask, const double EasingWeight)
{
	if (!BlendMask)
	{
		return;
	}

	if (!MaskSkeleton.IsValid())
	{
		MaskSkeleton = BlendMask->GetSkeleton();
	}

	const TArray<float>& AssetBoneWeights = BlendMask->GetSkeletonBoneWeights();
	const TArray<FBlendProfileStandaloneCachedData::FMaskedAttributeWeight> AssetAttributeWeights = BlendMask->GetSkeletonAttributeWeights();

	if (AssetBoneWeights.Num() > AccumulationBoneWeights.Num())
	{
		AccumulationBoneWeights.AddDefaulted(AssetBoneWeights.Num() - AccumulationBoneWeights.Num());
	}

	for (FBlendProfileStandaloneCachedData::FMaskedAttributeWeight AttributeWeight : AssetAttributeWeights)
	{
		if (float* CurrentWeight = AttributeWeightsMap.Find(AttributeWeight.Attribute))
		{
			const float DampedValue = 1.0f - AttributeWeight.Weight;
			const float EasingAdjustedWeight = DampedValue * EasingWeight;
			*CurrentWeight = FMath::Clamp(*CurrentWeight + EasingAdjustedWeight, 0.0f, 1.0f);
		}
		else
		{
			const float DampedValue = 1.0f - AttributeWeight.Weight;
			const float EasingAdjustedWeight = DampedValue * EasingWeight;
			AttributeWeightsMap.Add(AttributeWeight.Attribute, FMath::Clamp(EasingAdjustedWeight, 0.0f, 1.0f));
		}
	}

	// Since masking will remove the influence of a pose on bones, multiple masks cannot be blended as a series of tasks. 
	// The blend task therefore needs to be a culmination of all the weights and tables contributing to this blend provider.
	for (int32 BoneIndex = 0; BoneIndex < AssetBoneWeights.Num(); ++BoneIndex)
	{
		// First pass on calculating bone weight based on the asset data and easing results.
		// This value is the influence a particular mask will have on a bone given the asset weight and easing weight.

		// The weight in the asset is representative of what the expected value should be when easing is at 1.0 and no other masks are present
		// The expected value can be thought of as the result of subtracting a damping value from the default weight of 1.0.
		// i.e. Asset Weight = Default Weight - Damping Value, so the Damping Value = 1.0 - Asset Weight.

		// The weight and easing results determine the degree to which the values from the mask should affect the underlying pose.
		// These values act additively from mask to mask
		// So the ultimate result for this bone's damping value will be the sum of (Easing Amount * Damping Value) for all masks.

		const float AssetWeight = AssetBoneWeights[BoneIndex];
		const float DampingValue = 1.0f - AssetWeight;
		const float EasingAdjustedWeight = EasingWeight * DampingValue;
		// Accumulate easing damping values.
		const float CurrentBoneWeight = AccumulationBoneWeights[BoneIndex];
		AccumulationBoneWeights[BoneIndex] = FMath::Clamp(CurrentBoneWeight + EasingAdjustedWeight, 0.0, 1.0);
	}

	auto GatherCurveValues = [this, &EasingWeight](UE::Anim::FCurveElement CurveElement)
	{
		if (float* CurrentValue = CurveWeightsMap.Find(CurveElement.Name))
		{
			const float DampedValue = 1.0 - CurveElement.Value;
			const float EasingAdjustedValue = EasingWeight * DampedValue;
			*CurrentValue = FMath::Clamp(*CurrentValue + EasingAdjustedValue, 0.0f, 1.0f);
		}
		else
		{
			const float DampedValue = 1.0 - CurveElement.Value;
			const float EasingAdjustedValue = EasingWeight * DampedValue;
			CurveWeightsMap.Add(CurveElement.Name, FMath::Clamp(EasingAdjustedValue, 0.0f, 1.0f));
		}
	};

	BlendMask->GetSkeletonCurveWeights().ForEachElement(GatherCurveValues);
}

void FMovieSceneMaskBlendProvider::ResetAccumulationData()
{
	AccumulationBoneWeights.Reset();
	AttributeWeightsMap.Reset();
	CurveWeightsMap.Reset();
	MaskSkeleton = nullptr;
}

void FMovieSceneMaskBlendProvider::ResetTaskData()
{
	TaskBoneWeights.Reset();
	TaskAttributeWeights.Reset();
	TaskCurveWeights.Empty();
}


UMovieSceneAnimationMaskDecoration::UMovieSceneAnimationMaskDecoration(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{

}

UMovieSceneSection* UMovieSceneAnimationMaskDecoration::CreateNewSection()
{
	return NewObject<UMovieSceneAnimMixerMaskSection>(this, UMovieSceneAnimMixerMaskSection::StaticClass(), NAME_None, RF_Transactional);
}

void UMovieSceneAnimationMaskDecoration::AddSection(UMovieSceneSection* InSection)
{
	UMovieSceneAnimMixerMaskSection* NewMaskSection = Cast<UMovieSceneAnimMixerMaskSection>(InSection);
	if (!NewMaskSection)
	{
		return;
	}

	Modify();

	const TRange<FFrameNumber> NewSectionRange = NewMaskSection->GetRange();

	if (NewSectionRange.GetLowerBound().IsClosed() && NewSectionRange.GetUpperBound().IsClosed())
	{
		for (UMovieSceneSection* Section : MaskSections)
		{
			const TRange<FFrameNumber> CurrentSectionRange = Section->GetRange();
			if (CurrentSectionRange.GetUpperBound().IsOpen() || CurrentSectionRange.GetLowerBound().IsOpen())
			{
				continue;
			}
			if (CurrentSectionRange.Overlaps(NewSectionRange))
			{
				if (Section->GetInclusiveStartFrame() < NewMaskSection->GetInclusiveStartFrame())
				{
					Section->SetEndFrame(NewMaskSection->GetInclusiveStartFrame());
				}
				else
				{
					NewMaskSection->SetEndFrame(Section->GetInclusiveStartFrame());
				}
			}
		}
	}

	MaskSections.Add(NewMaskSection);

	MarkAsChanged();
#if WITH_EDITOR
	MarkStructureChanged();
#endif

	NewMaskSection->SetAnimMixerLayer(GetTypedOuter<UMovieSceneAnimationMixerLayer>());
}

void UMovieSceneAnimationMaskDecoration::RemoveSection(UMovieSceneSection& SectionToRemove)
{
	Modify();
	MaskSections.RemoveAll([&SectionToRemove](const UMovieSceneSection* InSection){ return InSection == &SectionToRemove; });
	MarkAsChanged();
#if WITH_EDITOR
	MarkStructureChanged();
#endif
}

#if WITH_EDITOR
void UMovieSceneAnimationMaskDecoration::PostEditUndo()
{
	Super::PostEditUndo();

	// Re-establish owning layer references after undo restores the section array.
	UMovieSceneAnimationMixerLayer* Layer = GetTypedOuter<UMovieSceneAnimationMixerLayer>();
	for (TObjectPtr<UMovieSceneSection> Section : MaskSections)
	{
		if (UMovieSceneAnimMixerMaskSection* MaskSection = Cast<UMovieSceneAnimMixerMaskSection>(Section))
		{
			MaskSection->SetAnimMixerLayer(Layer);
		}
	}

	MarkStructureChanged();
}
#endif