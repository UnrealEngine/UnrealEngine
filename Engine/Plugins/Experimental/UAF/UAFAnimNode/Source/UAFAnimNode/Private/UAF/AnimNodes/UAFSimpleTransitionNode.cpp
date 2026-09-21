// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFSimpleTransitionNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSimpleTransitionNode)

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFSimpleTransitionDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const
	{
		FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
		float ResolvedDuration = Duration.GetValue(VariablesOwner);
		if (ResolvedDuration <= 0.0f)
		{
			return Target;
		}

		return MakeAnimNode<FUAFSimpleTransitionNode>(Context, Source, Target, ResolvedDuration, static_cast<EAlphaBlendOption>(BlendOption.GetValue(VariablesOwner)), static_cast<EUAFTimedTransitionPhaseSync>(PhaseSync.GetValue(VariablesOwner)));
	}

	FUAFSimpleTransitionNode::FUAFSimpleTransitionNode(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr InSource, FUAFAnimNodePtr InTarget, float InDuration, EAlphaBlendOption InBlendOption, EUAFTimedTransitionPhaseSync PhaseSync)
		: FUAFTimedTransitionNode(Context, InSource, InTarget, InDuration, InBlendOption, PhaseSync)
	{
		InitializeAs<FUAFSimpleTransitionNode>(Context);

		if (InSource && InTarget && InDuration > 0.0f)
		{
			BlendAnimOp.SetDebugOwner(this);
			BlendAnimOp.SetBlendOption(InBlendOption);
			
			SetPostAnimOp(&BlendAnimOp);
		}
	}

	void FUAFSimpleTransitionNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_UAFSimpleTransitionNode, FColor::Blue);

		FUAFTimedTransitionNode::PreUpdate(Context);
		
		if (!IsComplete())
		{
			BlendAnimOp.SetInterpolationAlpha(GetTargetWeight());
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFSimpleTransitionNode::GetDebugName() const
	{
		static FString SimpleTransitionName("Simple Transition");
		return SimpleTransitionName;
	}

	UStruct* FUAFSimpleTransitionNode::GetDebugStruct() const
	{
		return FUAFSimpleTransitionDesc::StaticStruct();
	}
#endif

}
