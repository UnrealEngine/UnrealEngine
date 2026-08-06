// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFPushCachedPoseNode.h"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFPushCachedPoseNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFPushCachedPoseNode>(Context, *this);
	}

	FUAFPushCachedPoseNode::FUAFPushCachedPoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFPushCachedPoseNodeDesc& InDesc)
	: FUAFAnimNode(Context)
	{
		InitializeAs<FUAFPushCachedPoseNode>(Context);

		PushCachedPoseAnimOp.SetCachedPoseName(InDesc.CachedPoseName.GetValue(Context.GetVariablesOwner()));
		SetPostAnimOp(&PushCachedPoseAnimOp);
	}

#if UAF_TRACE_ENABLED
	FString FUAFPushCachedPoseNode::GetDebugName() const
	{
		static const FString Name("Push Cached Pose");
		return Name;
	}

	UStruct* FUAFPushCachedPoseNode::GetDebugStruct() const
	{
		return FUAFPushCachedPoseNodeDesc::StaticStruct();
	}
#endif
}
