// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationNotifies/AnimNotifyState_Alignment.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimRootMotionProvider.h"
#include "AHEasing/easing.h"
#include "HAL/IConsoleManager.h"
#include "VisualLogger/VisualLogger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNotifyState_Alignment)

bool g_bEnableExtraAlignmentVLogs = false;
static FAutoConsoleVariableRef CVarEnableExtraAlignmentVLogs(
	TEXT("Animation.Notify.Alignment.EnableExtraVLogs"),
	g_bEnableExtraAlignmentVLogs,
	TEXT("Enable Extra Alignment Visual Logger drawing (with a performance overhead)"));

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
	FTransform AlignmentTransform = RootBoneTransform;

    if (RootMotionProvider)
    {
    	FTransform ThisFrameRootMotionTransform;
    	if (RootMotionProvider->ExtractRootMotion(Output.CustomAttributes, ThisFrameRootMotionTransform))
    	{
    		if (const FTransform* TargetTransform = NamedTransforms.Find(AlignmentNotify->TransformName))
    		{
				static const FBox UnitBox(FVector(-10, -10, -10), FVector(10, 10, 10));
				UE_VLOG_OBOX(Output.AnimInstanceProxy->GetAnimInstanceObject(), "Alignment", Display, UnitBox, TargetTransform->ToMatrixWithScale(), FColor::Green, TEXT(""));
    		
    			FTransform PredictedRootMotion = FTransform::Identity;
    			bool bPredictedRootMotionValid = false;

    			if (PredictionMode == EAlignmentPredictionMode::AlignBone)
    			{
    				const FBoneContainer& RequiredBones = Output.AnimInstanceProxy->GetRequiredBones();	
    				FCompactPoseBoneIndex AlignBoneIndex = AlignBone.GetCompactPoseIndex(RequiredBones);
    				if (AlignBoneIndex.IsValid())
    				{
    					const FTransform& AlignBoneTransform  = Output.Pose.GetComponentSpaceTransform(AlignBoneIndex);
    					AlignmentTransform = AlignBoneTransform * ThisFrameRootMotionTransform * AlignmentTransform;;
    				}
    			}
    			else if (PredictionMode == EAlignmentPredictionMode::RootMotion)
    			{
#if ENABLE_VISUAL_LOG
    				if (g_bEnableExtraAlignmentVLogs)
    				{
    					// render the trajectory of the animation until the alignment point
    					
    					FTransform PredictedTransform = RootBoneTransform;
    					float PredictionTime = CurrentTime;
    					float TargetTime = EndTime + PostNotifyTargetTime;
    					float TimeStep = 1.0f/30.0f;
    					bool AltColor = false;
    					while(PredictionTime < TargetTime)
    					{
    						FVector PrevPosition = PredictedTransform.GetLocation();
    						PredictedTransform = AnimationAsset->ExtractRootMotion(FAnimExtractContext(static_cast<double>(PredictionTime), true, FDeltaTimeRecord(TimeStep), false)) * PredictedTransform;
    						UE_VLOG_SEGMENT(Output.AnimInstanceProxy->GetAnimInstanceObject(), "Alignment", Display, PrevPosition, PredictedTransform.GetLocation(), AltColor ? FColor::Yellow : FColor::Red, TEXT(""));
    						AltColor = !AltColor;
    						PredictionTime += TimeStep;
    					}
    				}
#endif
    				
					const float PredictionDelta = EndTime + PostNotifyTargetTime - CurrentTime ;
					PredictedRootMotion = AnimationAsset->ExtractRootMotion(FAnimExtractContext(static_cast<double>(CurrentTime), true, FDeltaTimeRecord(PredictionDelta), false));
					AlignmentTransform = PredictedRootMotion * AlignmentTransform;

    				// this predicted transform can be reused for the weight curve, but only if there was no time offset
    				bPredictedRootMotionValid = (PostNotifyTargetTime == 0.0f);
    				
					UE_VLOG_OBOX(Output.AnimInstanceProxy->GetAnimInstanceObject(), "Alignment", Display, UnitBox, AlignmentTransform.ToMatrixWithScale(), FColor::Blue, TEXT(""));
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
							PredictedRootMotion = AnimationAsset->ExtractRootMotion(FAnimExtractContext(static_cast<double>(CurrentTime), true, FDeltaTimeRecord(PredictionDelta), false));
						}
						
						const float RootMotionDistanceRemaining = PredictedRootMotion.GetLocation().Length();
						if (RootMotionDistanceRemaining > UE_SMALL_NUMBER)
						{
							const float RootMotionDistanceThisFrame = ThisFrameRootMotionTransform.GetLocation().Length();
							Weight = RootMotionDistanceThisFrame / RootMotionDistanceRemaining;
						}
					}
				}
    			
    			AlignmentTransform = AlignmentNotify->AlignOffset * AlignmentTransform;
    		
    			FQuat CurrentRotation = ThisFrameRootMotionTransform.GetRotation();
    			CurrentRotation = CurrentRotation * FMath::Lerp(FQuat::Identity, AlignmentTransform.GetRotation().Inverse() * TargetTransform->GetRotation(), Weight);
    			
    			FVector CurrentTranslationWS = RootBoneTransform.TransformVector(ThisFrameRootMotionTransform.GetTranslation());
    			CurrentTranslationWS += (TargetTransform->GetLocation() - AlignmentTransform.GetLocation())* Weight;

    			ThisFrameRootMotionTransform.SetRotation(CurrentRotation);
    			ThisFrameRootMotionTransform.SetTranslation(RootBoneTransform.InverseTransformVector(CurrentTranslationWS));

    			
    			RootMotionProvider->OverrideRootMotion(ThisFrameRootMotionTransform, Output.CustomAttributes);
    		}
    	}
    }
}

