// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextStateTreeContext.h"

#include "DataInterface/DataInterfaceStructAdapter.h"
#include "TraitCore/TraitStackBinding.h"
#include "TraitInterfaces/IBlendStack.h"
#include "TraitInterfaces/ISmoothBlend.h"
#include "TraitInterfaces/ITimeline.h"

bool FAnimNextStateTreeTraitContext::PushAnimationGraphOntoBlendStack(TNonNullPtr<UAnimNextAnimationGraph> InAnimationGraph, const FAlphaBlendArgs& InBlendArguments, TArrayView<const FInstancedStruct> PayloadStructs) const
{		
	if (Binding && Context)
	{
		UE::AnimNext::TTraitBinding<UE::AnimNext::IBlendStack> BlendStackBinding;
		if(Binding->GetInterface<UE::AnimNext::IBlendStack>(BlendStackBinding))
		{
			UE::AnimNext::IBlendStack::FGraphRequestPtr ActiveGraphRequest;
			BlendStackBinding.GetActiveGraph(*Context, ActiveGraphRequest);

			if (ActiveGraphRequest && ActiveGraphRequest->AnimationGraph == InAnimationGraph)
			{
				return true;
			}
			
			UE::AnimNext::IBlendStack::FGraphRequest NewGraphRequest;
			NewGraphRequest.BlendArgs = InBlendArguments;
			NewGraphRequest.AnimationGraph = InAnimationGraph.Get();
			NewGraphRequest.Payloads.Append(PayloadStructs);
			
			BlendStackBinding.PushGraph(*Context, MoveTemp(NewGraphRequest));

			return true;
		}
	}

	return false;
}

float FAnimNextStateTreeTraitContext::QueryPlaybackRatio(TNonNullPtr<UAnimNextAnimationGraph> InAnimationGraph) const
{
	if (Binding && Context)
	{
		UE::AnimNext::TTraitBinding<UE::AnimNext::ITimeline> Timeline;
		if (Binding->GetInterface<UE::AnimNext::ITimeline>(Timeline))
		{
			UE::AnimNext::FTimelineProgress Progress = Timeline.GetProgress(*Context);

			return Progress.GetPositionRatio();
		}
	}

	return 1.0f;
}
