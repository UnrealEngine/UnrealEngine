// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFWritePoseToCacheNode.h"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFWritePoseToCacheNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFWritePoseToCacheNode>(Context, *this);
	}

	FUAFWritePoseToCacheNode::FUAFWritePoseToCacheNode(FUAFAnimGraphUpdateContext& Context, const FUAFWritePoseToCacheNodeDesc& InDesc)
	: FUAFModifierAnimNode(Context)
	{
		InitializeAs<FUAFWritePoseToCacheNode>(Context);
		InitializeModifier(Context, InDesc);

		const FName CachedName = InDesc.CachedPoseName.GetValue(Context.GetVariablesOwner());
		CachePoseAnimOp.SetCachedPoseName(CachedName);
		PushCachedPoseAnimOp.SetCachedPoseName(CachedName);

		CachePoseOps.Add(&CachePoseAnimOp);
		if (InDesc.bAutoPushCachedPoseReference)
		{
			CachePoseOps.Add(&PushCachedPoseAnimOp);
		}

		CachePoseAnimOpsView = FUAFAnimOpArrayView::Make(CachePoseOps);
		SetPostAnimOp(&CachePoseAnimOpsView);
	}

#if UAF_TRACE_ENABLED
	FString FUAFWritePoseToCacheNode::GetDebugName() const
	{
		static const FString Name("Write Pose To Cache");
		return Name;
	}

	UStruct* FUAFWritePoseToCacheNode::GetDebugStruct() const
	{
		return FUAFWritePoseToCacheNodeDesc::StaticStruct();
	}
#endif
}
