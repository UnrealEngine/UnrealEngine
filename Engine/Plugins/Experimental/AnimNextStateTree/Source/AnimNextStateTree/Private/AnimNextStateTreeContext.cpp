// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextStateTreeContext.h"
#include "Factory/AnimGraphFactory.h"
#include "TraitCore/NodeInstance.h"
#include "TraitCore/TraitStackBinding.h"
#include "TraitInterfaces/IBlendStack.h"
#include "TraitInterfaces/ITimeline.h"

bool FAnimNextStateTreeTraitContext::PushAssetOntoBlendStack(TNonNullPtr<UObject> InAsset, const FAlphaBlendArgs& InBlendArguments, const FAnimNextFactoryParams& InFactoryParams) const
{
	using namespace UE::AnimNext;

	TTraitBinding<IBlendStack> BlendStackBinding;
	if(!Binding->GetStackInterface<IBlendStack>(BlendStackBinding))
	{
		return false;
	}

	// Instantiate/get a graph from the params
	const UAnimNextAnimationGraph* AnimationGraph = FAnimGraphFactory::GetOrBuildGraph(InAsset, InFactoryParams.GetBuilder());
	if(AnimationGraph == nullptr)
	{
		return false;
	}

	IBlendStack::FGraphRequest NewGraphRequest;
	NewGraphRequest.BlendArgs = InBlendArguments;
	NewGraphRequest.FactoryObject = InAsset;
	NewGraphRequest.AnimationGraph = AnimationGraph;
	NewGraphRequest.FactoryParams = InFactoryParams;

	BlendStackBinding.PushGraph(*Context, MoveTemp(NewGraphRequest));

	return true;
}

float FAnimNextStateTreeTraitContext::QueryPlaybackRatio(TNonNullPtr<UObject> InAsset) const
{
	UE::AnimNext::TTraitBinding<UE::AnimNext::ITimeline> Timeline;
	if (Binding->GetStackInterface<UE::AnimNext::ITimeline>(Timeline))
	{
		return Timeline.GetState(*Context).GetPositionRatio();
	}

	return 1.0f;
}

FAnimNextGraphInstance& FAnimNextStateTreeTraitContext::GetGraphInstance() const
{
	return Binding->GetTraitPtr().GetNodeInstance()->GetOwner();
}