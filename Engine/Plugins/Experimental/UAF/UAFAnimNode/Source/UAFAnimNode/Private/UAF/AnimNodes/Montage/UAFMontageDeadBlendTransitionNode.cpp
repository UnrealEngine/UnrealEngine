// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodes/Montage/UAFMontageDeadBlendTransitionNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"

namespace UE::UAF
{
	FUAFMontageDeadBlendTransitionNode::FUAFMontageDeadBlendTransitionNode(
		FUAFAnimGraphUpdateContext& Context,
		FUAFAnimNodePtr InSource,
		FUAFAnimNodePtr InTarget,
		const FPoseValueBundleSnapshot& InPrevSource,
		const FPoseValueBundleSnapshot& InCurrSource,
		const float InDuration,
		const float InPoseDeltaTime,
		const EAlphaBlendOption InBlendOption,
		const FUAFExtrapolateTowardsSettings& InExtrapolationSettings)
		: FUAFDeadBlendTransitionNode(Context, InSource, InTarget, InDuration, InBlendOption, EUAFTimedTransitionPhaseSync::None, InExtrapolationSettings)
	{
		InitializeAs<FUAFMontageDeadBlendTransitionNode>(Context);

		// Both source poses were recorded before this update.
		// The target is the rebuilt montage tree and has no history.
		if (InSource && InTarget && InDuration > 0.0f)
		{
			SetHistory(InPrevSource, InCurrSource, /*InPrevTarget*/ nullptr, InPoseDeltaTime);
		}
	}

	void FUAFMontageDeadBlendTransitionNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		SCOPED_NAMED_EVENT(AnimNode_Update_UAFMontageDeadBlendTransitionNode, FColor::Blue);

		PruneCompletedMontageTransition();

		FUAFDeadBlendTransitionNode::PreUpdate(Context);
	}

	void* FUAFMontageDeadBlendTransitionNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == IUAFMontageTransitionNode::InterfaceId)
		{
			return static_cast<IUAFMontageTransitionNode*>(this);
		}

		if (Id == IUAFMontageInertializationTransitionNode::InterfaceId)
		{
			return static_cast<IUAFMontageInertializationTransitionNode*>(this);
		}

		if (Id == FUAFMontageDeadBlendTransitionNode::InterfaceId)
		{
			return this;
		}

		return FUAFDeadBlendTransitionNode::GetInterface(Id, VisitorStack);
	}

	float FUAFMontageDeadBlendTransitionNode::GetChildBlendWeight(int32 ChildIndex) const
	{
		// The cross-fade happens in our blend ops, so the target keeps full weight for everything that reads it, e.g. notifies from the slot input.
		// The source is the recorded slot output and carries no notifies.
		return (ChildIndex == SourceChildIndex) ? 0.0f : 1.0f;
	}

	void FUAFMontageDeadBlendTransitionNode::SetMontageTree(const FUAFAnimNodePtr& NewMontageTree)
	{
		SetTarget(NewMontageTree);
	}

	FUAFAnimNodePtr FUAFMontageDeadBlendTransitionNode::SetSourceNode(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr NewSource)
	{
		ensureMsgf(false, TEXT("FUAFMontageDeadBlendTransitionNode does not support replacing its source."));
		return nullptr;
	}

	EUAFMontageTransitionState FUAFMontageDeadBlendTransitionNode::GetMontageTransitionState() const
	{
		// One-directional: always resolves to the rebuilt montage tree once the blend has elapsed.
		return IsComplete() ? EUAFMontageTransitionState::BlendCompleteToTarget : EUAFMontageTransitionState::BlendActive;
	}

#if UAF_TRACE_ENABLED
	FString FUAFMontageDeadBlendTransitionNode::GetDebugName() const
	{
		static FString MontageDeadBlendTransitionName("Montage Dead Blend Transition");
		return MontageDeadBlendTransitionName;
	}

	UStruct* FUAFMontageDeadBlendTransitionNode::GetDebugStruct() const
	{
		return FUAFTransitionDesc::StaticStruct();
	}
#endif
}
