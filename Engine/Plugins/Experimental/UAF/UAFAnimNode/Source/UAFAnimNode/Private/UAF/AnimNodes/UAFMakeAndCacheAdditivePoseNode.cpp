// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFMakeAndCacheAdditivePoseNode.h"

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFMakeAndCacheAdditivePoseNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFMakeAndCacheAdditivePoseNode>(Context, *this);
	}

	FUAFMakeAndCacheAdditivePoseNode::FUAFMakeAndCacheAdditivePoseNode(FUAFAnimGraphUpdateContext& Context, const FUAFMakeAndCacheAdditivePoseNodeDesc& InDesc)
	: FUAFModifierAnimNode(Context)
	{
		InitializeAs<FUAFMakeAndCacheAdditivePoseNode>(Context);
		InitializeModifier(Context, InDesc);

		if (HasChild())
		{
			PushCachedBaseAnimOp.SetCachedPoseName(InDesc.BaseCachedPoseName.GetValue(Context.GetVariablesOwner()));
			CacheAdditivePoseAnimOp.SetCachedPoseName(InDesc.AdditiveCachedPoseName.GetValue(Context.GetVariablesOwner()));

			MakeDynamicAdditiveAnimOp.SetMeshSpaceAdditive(InDesc.bCreateMeshSpaceAdditive);

			if (InDesc.bKeepSourceOnStack)
			{
				MakeAndCacheAnimOps.Add(&DuplicateSourceAnimOp);
			}
			MakeAndCacheAnimOps.Add(&PushCachedBaseAnimOp);
			MakeAndCacheAnimOps.Add(&SwapBaseAndSourceAnimOp);
			MakeAndCacheAnimOps.Add(&MakeDynamicAdditiveAnimOp);
			MakeAndCacheAnimOps.Add(&CacheAdditivePoseAnimOp);

			MakeAndCacheAdditiveAnimOpsView = FUAFAnimOpArrayView::Make(MakeAndCacheAnimOps);
			SetPostAnimOp(&MakeAndCacheAdditiveAnimOpsView);
		}
	}
}
