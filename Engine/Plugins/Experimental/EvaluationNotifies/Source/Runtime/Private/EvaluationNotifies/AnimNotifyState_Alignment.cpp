// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationNotifies/AnimNotifyState_Alignment.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimRootMotionProvider.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNotifyState_Alignment)

void FAlignmentNotifyInstance::Start(const UAnimSequenceBase* AnimationAsset)
{
	UNotifyState_Alignment* AlignmentNotify = Cast<UNotifyState_Alignment>(AnimNotify);
	AlignBone = AlignmentNotify->AlignBone;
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
    			// simple linear blend weight
    			float TimeRemaining = EndTime-CurrentTime;
    			float Weight = TimeRemaining <= 0.f ? 1.f : FMath::Min(1.f, DeltaTime / TimeRemaining);
    		
				const FBoneContainer& RequiredBones = Output.AnimInstanceProxy->GetRequiredBones();	
    			FCompactPoseBoneIndex AlignBoneIndex = AlignBone.GetCompactPoseIndex(RequiredBones);
    			if (AlignBoneIndex.IsValid())
    			{
    				const FTransform& AlignBoneTransform  = Output.Pose.GetComponentSpaceTransform(AlignBoneIndex);
    				RootBoneTransform = AlignBoneTransform * ThisFrameRootMotionTransform * RootBoneTransform;;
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

