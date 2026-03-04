// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextStateTreeContext.h"

#include <limits>
#include "Factory/AnimGraphFactory.h"
#include "TraitCore/NodeInstance.h"
#include "TraitCore/TraitStackBinding.h"
#include "TraitInterfaces/IBlendStack.h"
#include "TraitInterfaces/ITimeline.h"
#include "UAF/BlendProfile/UAFBlendProfile.h"
#include "Traits/BlendSmootherPerBoneTraitData.h"

bool FAnimNextStateTreeTraitContext::PushAssetOntoBlendStack(UE::UAF::FGraphAssetHandleConstView InAsset, const FAlphaBlendArgs& InBlendArguments, const UUAFBlendProfile* InBlendProfile) const
{
	using namespace UE::UAF;

	TTraitBinding<IBlendStack> BlendStackBinding;
	if(!Binding->GetStackInterface<IBlendStack>(BlendStackBinding))
	{
		return false;
	}

	// Instantiate/get a graph from the params
	FAnimNextFactoryParams Params = FAnimGraphFactory::GetDefaultParamsForAsset(InAsset);
	const UUAFAnimGraph* AnimationGraph = FAnimGraphFactory::GetOrBuildGraph(InAsset);
	if(AnimationGraph == nullptr)
	{
		return false;
	}

	IBlendStack::FGraphRequest NewGraphRequest;
	NewGraphRequest.BlendArgs = InBlendArguments;
	// Todo: change to asset handle?
	TArray<const UObject*> Objects;
	InAsset.GetPtr()->GetObjectReferences(Objects);
	NewGraphRequest.FactoryObject = Objects.Num() > 0 ? Objects[0] : nullptr;
	NewGraphRequest.AnimationGraph = AnimationGraph;
	NewGraphRequest.FactoryParams = Params;
	NewGraphRequest.BlendProfile = InBlendProfile;

	BlendStackBinding.PushGraph(*Context, MoveTemp(NewGraphRequest));

	return true;
}

float FAnimNextStateTreeTraitContext::QueryPlaybackRatio() const
{
	UE::UAF::TTraitBinding<UE::UAF::ITimeline> Timeline;
	if (Binding->GetStackInterface<UE::UAF::ITimeline>(Timeline))
	{
		UE::UAF::FTimelineState TimelineState;
		if (Timeline.GetState(*Context, TimelineState))
		{
			return TimelineState.GetPositionRatio();
		}
	}

	return 1.0f;
}

float FAnimNextStateTreeTraitContext::QueryTimeLeft() const
{
	UE::UAF::TTraitBinding<UE::UAF::ITimeline> Timeline;
	if (Binding->GetStackInterface<UE::UAF::ITimeline>(Timeline))
	{
		UE::UAF::FTimelineState TimelineState;
		if (Timeline.GetState(*Context, TimelineState))
		{
			return TimelineState.GetTimeLeft();
		}
	}

	return std::numeric_limits<float>::infinity();
}

float FAnimNextStateTreeTraitContext::QueryDuration() const
{
	UE::UAF::TTraitBinding<UE::UAF::ITimeline> Timeline;
	if (Binding->GetStackInterface<UE::UAF::ITimeline>(Timeline))
	{
		UE::UAF::FTimelineState TimelineState;
		if (Timeline.GetState(*Context, TimelineState))
		{
			return TimelineState.GetDuration();
		}
	}

	return 0.0f;
}

bool FAnimNextStateTreeTraitContext::QueryIsLooping() const
{
	UE::UAF::TTraitBinding<UE::UAF::ITimeline> Timeline;
	if (Binding->GetStackInterface<UE::UAF::ITimeline>(Timeline))
	{
		UE::UAF::FTimelineState TimelineState;
		if (Timeline.GetState(*Context, TimelineState))
		{
			return TimelineState.IsLooping();
		}
	}

	return false;
}

FAnimNextGraphInstance& FAnimNextStateTreeTraitContext::GetGraphInstance() const
{
	return Binding->GetTraitPtr().GetNodeInstance()->GetOwner();
}