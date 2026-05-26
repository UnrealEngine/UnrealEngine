// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFSteeringNode.h"

#include "UAF/AnimNodes/IUAFRootMotionProvider.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"

namespace UE::UAF
{
FUAFAnimNodePtr FUAFSteeringNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeAnimNode<FUAFSteeringNode>(Context, *this);
}

FUAFSteeringNode::FUAFSteeringNode(FUAFAnimGraphUpdateContext& Context, const FUAFSteeringNodeDesc& InData)
	: FUAFModifierAnimNode(Context)
	, Data(&InData)
{
	InitializeAs<FUAFSteeringNode>(Context);
	InitializeModifier(Context, InData);
	
	if (FUAFAnimNodePtr Child = GetChild())
	{
		// Update interfaces
		SteeringAnimOp.RootMotionProvider = Child->FindInterface<IUAFRootMotionProvider>();
		SteeringAnimOp.Timeline = Child->FindInterface<IUAFAnimNodeTimeline>();
	}

	SetPostAnimOp(&SteeringAnimOp);

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	RegisterInterfaceCache(CachedRootMotionProviderInterface);
	RegisterInterfaceCache(CachedTimelineInterface);
#endif
}

#if UAF_TRACE_ENABLED
FString FUAFSteeringNode::GetDebugName() const
{
	static FString SteeringNodeName("Steering");
	return SteeringNodeName;
}

UStruct* FUAFSteeringNode::GetDebugStruct() const
{
	return FUAFSteeringNodeDesc::StaticStruct();
}
#endif // UAF_TRACE_ENABLED

void FUAFSteeringNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	// Update Op with bindable values
	SteeringAnimOp.Alpha = Data->Alpha.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.AnimatedTargetTime = Data->AnimatedTargetTime.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.DisableAdditiveBelowSpeed = Data->DisableAdditiveBelowSpeed.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.DisableSteeringBelowSpeed = Data->DisableSteeringBelowSpeed.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.TargetOrientation = Data->TargetOrientation.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.RootBoneTransform = Data->RootBoneTransform.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.ProceduralTargetTime = Data->ProceduralTargetTime.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.RootMotionAngleThresholdDegrees = Data->RootMotionAngleThresholdDegrees.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.MinScaleRatio = Data->MinScaleRatio.GetValue(Context.GetVariablesOwner());
	SteeringAnimOp.MaxScaleRatio = Data->MaxScaleRatio.GetValue(Context.GetVariablesOwner());
	
	UAF_TRACE_ANIMNODE_VALUE(Context, this, "Alpha", SteeringAnimOp.Alpha);
	UAF_TRACE_ANIMNODE_VALUE(Context, this, "TargetOrientation", FStructView::Make(SteeringAnimOp.TargetOrientation));
	
	FUAFAnimNode::PreUpdate(Context);
}

void FUAFSteeringNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
{
	SCOPED_NAMED_EVENT(AnimNode_Steering_PostUpdate, FColor::Red);

	FUAFAnimNode::PostUpdate(Context);

	SteeringAnimOp.DeltaTime = Context.GetDeltaTime();

	if (FUAFAnimNodePtr Child = GetChild())
	{
		// Update interfaces: they can change in PreUpdate for e.g. transitions
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
		SteeringAnimOp.RootMotionProvider = Child->FindInterface<IUAFRootMotionProvider>(CachedRootMotionProviderInterface);
		SteeringAnimOp.Timeline = Child->FindInterface<IUAFAnimNodeTimeline>(CachedTimelineInterface);
#else
		SteeringAnimOp.RootMotionProvider = Child->FindInterface<IUAFRootMotionProvider>();
		SteeringAnimOp.Timeline = Child->FindInterface<IUAFAnimNodeTimeline>();
#endif
	}
}
}
