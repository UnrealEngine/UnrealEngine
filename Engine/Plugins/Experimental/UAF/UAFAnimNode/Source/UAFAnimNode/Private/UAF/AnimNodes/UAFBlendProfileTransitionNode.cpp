// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFBlendProfileTransitionNode.h"

#include "UAF/BlendProfile/UAFBlendProfile.h"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFBlendProfileTransitionDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const
	{
		FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
		float ResolvedDuration = Duration.GetValue(VariablesOwner);
		if (ResolvedDuration <= 0.0f)
		{
			return Target;
		}

		if (!BlendProfile)
		{
			return MakeAnimNode<FUAFSimpleTransitionNode>(Context, Source, Target, ResolvedDuration, static_cast<EAlphaBlendOption>(BlendOption.GetValue(VariablesOwner)));
		}

		return MakeAnimNode<FUAFBlendProfileTransitionNode>(Context, Source, Target, BlendProfile.Get(), ResolvedDuration, static_cast<EAlphaBlendOption>(BlendOption.GetValue(VariablesOwner)));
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

	void FUAFBlendProfileTransitionNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_UAFProfileTransitionNode, FColor::Blue);

		FUAFTimedTransitionNode::PreUpdate(Context);
		
		if (!IsComplete())
		{
			BlendAnimOp.SetLinearWeightB(GetTargetWeight());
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
