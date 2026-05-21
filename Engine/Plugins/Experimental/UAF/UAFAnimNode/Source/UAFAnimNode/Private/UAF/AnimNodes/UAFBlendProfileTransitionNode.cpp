// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFBlendProfileTransitionNode.h"

#include "UAF/BlendProfile/UAFBlendProfile.h"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFBlendProfileTransitionDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const
	{
		if (Duration <= 0.0f)
		{
			return Target;
		}

		if (!BlendProfile)
		{
			return MakeAnimNode<FUAFSimpleTransitionNode>(Context, Source, Target, Duration, BlendOption);
		}

		return MakeAnimNode<FUAFBlendProfileTransitionNode>(Context, Source, Target, BlendProfile.Get(), Duration, BlendOption);
	}

	FUAFBlendProfileTransitionNode::FUAFBlendProfileTransitionNode(
		FUAFAnimGraphUpdateContext& Context,
		FUAFAnimNodePtr InSource,
		FUAFAnimNodePtr InTarget,
		TNonNullPtr<UUAFBlendProfile> InBlendProfile,
		float InBaseDuration,
		EAlphaBlendOption InBlendOption)
		: FUAFTimedTransitionNode(Context, InSource, InTarget, InBaseDuration, InBlendOption)
		, BlendAnimOp(InBlendProfile, InBlendOption)
	{
		checkf(InSource || InTarget, TEXT("Must have a source and/or target to generate a transition"));
		checkf(InSource != InTarget, TEXT("Cannot transition to/from the same nodes"));
		checkf(InBaseDuration > 0.0f, TEXT("Profile transition must have a positive duration"));
		InitializeAs<FUAFBlendProfileTransitionNode>(Context);

		BlendAnimOp.SetDebugOwner(this);

		SetPostAnimOp(&BlendAnimOp);
	}

	void FUAFBlendProfileTransitionNode::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_UAFProfileTransitionNode, FColor::Blue);

		FUAFTimedTransitionNode::PreUpdate(GraphContext);
		
		if (!IsComplete())
		{
			const float SourceWeight = TimeRemaining / Duration;
			const float TargetWeight = 1.0f - SourceWeight;

			BlendAnimOp.SetLinearWeightB(TargetWeight);
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFBlendProfileTransitionNode::GetDebugName() const
	{
		static FString BlendProfileTransitionName("Blend Profile Transition");
		return BlendProfileTransitionName;
	}

	UStruct* FUAFBlendProfileTransitionNode::GetDebugStruct() const
	{
		return FUAFBlendProfileTransitionDesc::StaticStruct();
	}
#endif
}
