// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationNotifies/AnimNotifyState_Alignment.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimRootMotionProvider.h"
#include "AHEasing/easing.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNotifyState_Alignment)

void FAlignmentNotifyInstance::Start(const UAnimSequenceBase* AnimationAsset)
{
	UNotifyState_Alignment* AlignmentNotify = Cast<UNotifyState_Alignment>(AnimNotify);
	AlignBone = AlignmentNotify->AlignBone;
	PredictionMode = AlignmentNotify->PredictionMode;
	PostNotifyTargetTime = AlignmentNotify->PostNotifyTargetTime;
	WeightCurve = AlignmentNotify->WeightCurve;
}

float FAlignmentNotifyInstance::GetWeightThisFrame(float CurrentTime, float DeltaTime)
{
	float Weight;
	const float CurrentRelativeTime = (CurrentTime-StartTime)/(EndTime-StartTime);
	switch(WeightCurve)
	{
		case EAlignmentWeightCurveType::EaseIn:
			Weight = CubicEaseIn(CurrentRelativeTime);
			break;
		case EAlignmentWeightCurveType::EaseOut:
			Weight = CubicEaseOut(CurrentRelativeTime);
			break;
		case EAlignmentWeightCurveType::EaseInOut:
			Weight = CubicEaseInOut(CurrentRelativeTime);
			break;
	
		default:
			Weight = CurrentRelativeTime;
	}
	const float RemainingWeight = 1 - PreviousCurveWeight;
	const float DeltaWeight = Weight - PreviousCurveWeight;
	const float ThisFrameWeight = DeltaWeight / RemainingWeight;
	PreviousCurveWeight = Weight;
	return ThisFrameWeight;
}	

void FAlignmentNotifyInstance::Update(const UAnimSequenceBase* AnimationAsset, float CurrentTime, float DeltaTime, 
                                   FTransform& RootBoneTransform, const TMap<FName, FTransform>& NamedTransforms, FComponentSpacePoseContext& Output, TArray<FBoneTransform>& OutBoneTransforms)
{
	UNotifyState_Alignment* AlignmentNotify = Cast<UNotifyState_Alignment>(AnimNotify);
	if (!AlignBone.HasValidSetup())
	{
		const FBoneContainer& RequiredBones = Output.AnimInstanceProxy->GetRequiredBones();	
		AlignBone.Initialize(RequiredBones);
	}

	const UE::Anim::IAnimRootMotionProvider* RootMotionProvider = UE::Anim::IAnimRootMotionProvider::Get();
    ensureMsgf(RootMotionProvider, TEXT("Alignment expected a valid root motion delta provider interface."));

    if (RootMotionProvider)
    {
    	FTransform ThisFrameRootMotionTransform;
    	if (RootMotionProvider->ExtractRootMotion(Output.CustomAttributes, ThisFrameRootMotionTransform))
    	{
    		if (const FTransform* TargetTransform = NamedTransforms.Find(AlignmentNotify->TransformName))
    		{
    			FTransform PredictedRootMotion = FTransform::Identity;
    			bool bPredictedRootMotionValid = false;

    			if (PredictionMode == EAlignmentPredictionMode::AlignBone)
    			{
    				const FBoneContainer& RequiredBones = Output.AnimInstanceProxy->GetRequiredBones();	
    				FCompactPoseBoneIndex AlignBoneIndex = AlignBone.GetCompactPoseIndex(RequiredBones);
    				if (AlignBoneIndex.IsValid())
    				{
    					const FTransform& AlignBoneTransform  = Output.Pose.GetComponentSpaceTransform(AlignBoneIndex);
    					RootBoneTransform = AlignBoneTransform * ThisFrameRootMotionTransform * RootBoneTransform;;
    				}
    			}
    			else if (PredictionMode == EAlignmentPredictionMode::RootMotion)
    			{
    				const float PredictionDelta = EndTime + PostNotifyTargetTime - CurrentTime ;
    				PredictedRootMotion = AnimationAsset->ExtractRootMotion(CurrentTime, PredictionDelta, false);
    				RootBoneTransform = RootBoneTransform * PredictedRootMotion;

    				// this predicted transform can be reused for the weight curve, but only if there was no time offset
    				bPredictedRootMotionValid = (PostNotifyTargetTime == 0.0f);
    			}
 
    			float Weight = GetWeightThisFrame(CurrentTime, DeltaTime);
    		
				if (WeightCurve == EAlignmentWeightCurveType::FromRootMotion)
				{
					// override the weight with a weight computed based on remaining root motion in the animation
					
					if (Weight < 1.0f)
					{
						if (!bPredictedRootMotionValid)
						{
							// if we didn't already predict root motion above, or we predicted to a time offset, then compute the root motion to the end of the notify here
							const float PredictionDelta = EndTime - CurrentTime;
							PredictedRootMotion = AnimationAsset->ExtractRootMotion(CurrentTime, PredictionDelta, false);
						}
						
						const float RootMotionDistanceRemaining = PredictedRootMotion.GetLocation().Length();
						if (RootMotionDistanceRemaining > UE_SMALL_NUMBER)
						{
							const float RootMotionDistanceThisFrame = ThisFrameRootMotionTransform.GetLocation().Length();
							Weight = RootMotionDistanceThisFrame / RootMotionDistanceRemaining;
						}
					}
				}
    			
    			RootBoneTransform = AlignmentNotify->AlignOffset * RootBoneTransform;
    		
    			FTransform RelativeOffset = TargetTransform->GetRelativeTransform(RootBoneTransform);

    			FTransform ScaledOffset = FTransform(FMath::Lerp(FQuat::Identity, RelativeOffset.GetRotation(), Weight),
														Weight * RelativeOffset.GetTranslation());

    			RootMotionProvider->OverrideRootMotion(ThisFrameRootMotionTransform * ScaledOffset, Output.CustomAttributes);
    		}
    	}
    }
}

