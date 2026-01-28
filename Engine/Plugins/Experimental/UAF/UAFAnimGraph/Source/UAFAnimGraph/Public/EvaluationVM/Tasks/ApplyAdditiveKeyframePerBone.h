// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EvaluationVM/Tasks/ApplyAdditiveKeyframe.h"

#include "ApplyAdditiveKeyframePerBone.generated.h"

#define UE_API UAFANIMGRAPH_API

struct FBlendSampleData;
class IBlendProfileInterface;

/*
 * Apply Additive Keyframe Per Bone Task
 *
 * This pops the top two keyframes from the VM keyframe stack, it applies an additive keyframe with a weight per bone onto its base, 
 * and pushes back the result onto the stack.
 * If no valid blend data is provided it will revert back to a full pose additive application. 
 * 
 * The top pose should be the additive keyframe and the second to the top the base keyframe.
 */
USTRUCT()
struct FUAFApplyAdditiveKeyframePerBoneTask : public FAnimNextApplyAdditiveKeyframeTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FUAFApplyAdditiveKeyframePerBoneTask)

	static UE_API FUAFApplyAdditiveKeyframePerBoneTask Make(const float BlendWeight, const FBlendSampleData& BlendData, bool bPerBoneDataUsesSkeletonIndex);
	static UE_API FUAFApplyAdditiveKeyframePerBoneTask Make(const FName& AlphaSourceCurveName, const int8 AlphaCurveInputIndex, TFunction<float(float)> InputScaleBiasClampFn, const FBlendSampleData& BlendData, bool bPerBoneDataUsesSkeletonIndex);

	UE_API virtual void Execute(UE::UAF::FEvaluationVM& VM) const override;

	const FBlendSampleData* BlendData = nullptr;
	bool bPerBoneDataUsesSkeletonIndex = false;
};

/*
 * Apply Additive Keyframe Per Bone Task
 *
 * This pops the top two keyframes from the VM keyframe stack, 
 * it applies an additive keyframe with a weight per bone based on the given blend profile onto its base and pushes back the result onto the stack.
 * If no valid blend profile is provided it will revert back to a full pose additive application. 
 * 
 * The top pose should be the additive keyframe and the second to the top the base keyframe.
 * 
 * This task currently only supports hierarchy table based blend profiles.
 */
USTRUCT()
struct FUAFApplyAdditiveKeyframeWithBlendProfileTask : public FAnimNextApplyAdditiveKeyframeTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FUAFApplyAdditiveKeyframeWithBlendProfileTask)
	
	static UE_API FUAFApplyAdditiveKeyframeWithBlendProfileTask Make(const float InBlendWeight, const TSharedPtr<const IBlendProfileInterface>& InBlendProfileInterface);
	
	UE_API virtual void Execute(UE::UAF::FEvaluationVM& VM) const override;
	
	TSharedPtr<const IBlendProfileInterface> BlendProfileInterface = nullptr;
};


#undef UE_API
