// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFSimpleTransitionNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSimpleTransitionNode)

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFSimpleTransitionDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const
	{
		if (Duration <= 0.0f)
		{
			return Target;
		}

		return MakeAnimNode<FUAFSimpleTransitionNode>(Context, Source, Target, Duration, BlendOption, PhaseSync);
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

	void FUAFSimpleTransitionNode::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_UAFBasocTransitionNode, FColor::Blue);

		FUAFTimedTransitionNode::PreUpdate(GraphContext);
		
		if (!IsComplete())
		{
			const float SourceWeight = TimeRemaining / Duration;
			const float TargetWeight = 1.0f - SourceWeight;
			
			BlendAnimOp.SetInterpolationAlpha(TargetWeight);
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
