// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFCachePoseNode.h"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFCachePoseNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFCachePoseNode>(Context, *this);
	}

	FUAFCachePoseNode::FUAFCachePoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFCachePoseNodeDesc& InDesc)
	: FUAFModifierAnimNode(Context)
	{
		InitializeAs<FUAFCachePoseNode>(Context);
		InitializeModifier(Context, InDesc);

		if (HasChild())
		{
			const FName CachedName = InDesc.CachedPoseName.GetValue(Context.GetVariablesOwner());
			CachePoseAnimOp.SetCachedPoseName(CachedName);
			PushCachedPoseAnimOp.SetCachedPoseName(CachedName);

			CachePoseOps.Add(&CachePoseAnimOp);
			if (InDesc.bPushBackOntoStack)
			{
				CachePoseOps.Add(&PushCachedPoseAnimOp);
			}

			CachePoseAnimOpsView = FUAFAnimOpArrayView::Make(CachePoseOps);
			SetPostAnimOp(&CachePoseAnimOpsView);
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFCachePoseNode::GetDebugName() const
	{
		static const FString Name("Cache Pose");
		return Name;
	}

	UStruct* FUAFCachePoseNode::GetDebugStruct() const
	{
		return FUAFCachePoseNodeDesc::StaticStruct();
	}
#endif
}
