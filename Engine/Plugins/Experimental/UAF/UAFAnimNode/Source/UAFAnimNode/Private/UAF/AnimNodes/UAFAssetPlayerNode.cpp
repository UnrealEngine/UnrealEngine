// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFAssetPlayerNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAFAssetInstance.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include <UAF/AnimNodeCore/UAFAnimNodeFactory.h>

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAssetPlayerNode)

namespace UE::UAF
{
FUAFAssetPlayerNode::FUAFAssetPlayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFAssetPlayerNodeDesc& InDesc)
	: FUAFBlendStackNode(Context)
	, Desc(InDesc)
{
	InitializeAs<FUAFAssetPlayerNode>(Context);
	
	UpdateChildNode(Context);
}
	
void FUAFAssetPlayerNode::UpdateChildNode(FUAFAnimGraphUpdateContext& Context)
{
	UObject* NewAsset = Desc.Asset.GetValue(Context.GetVariablesOwner());

	UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", NewAsset);

	if (!HasValidChild() || NewAsset != CurrentAsset)
	{
		CurrentAsset = NewAsset;
		
		FUAFAnimNodePtr CurrentNode;
		if (NewAsset)
		{
			CurrentNode = FUAFAnimNodeFactory::CreateUAFAnimNodeFromObject(NewAsset, Context);
		}
		
		if (!CurrentNode.IsValid())
		{
			CurrentNode = MakeAnimNode<FUAFNullPoseNode>(Context);
		}
		
		TransitionTo(Context, CurrentNode, Desc.Transition.GetPtr());
	}
}

void FUAFAssetPlayerNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	FUAFBlendStackNode::PreUpdate(Context);
	
	UpdateChildNode(Context);
}

#if UAF_TRACE_ENABLED

FString FUAFAssetPlayerNode::GetDebugName() const
{
	static FString AssetPlayerName("Asset Player");
	return AssetPlayerName;
}

UStruct* FUAFAssetPlayerNode::GetDebugStruct() const
{
	return FUAFAssetPlayerNodeDesc::StaticStruct();
}

#endif


FUAFAnimNodePtr FUAFAssetPlayerNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	if (EvaluationFrequency == EBlendStackEvaluationFrequency::OnCreate || !Asset.HasBinding())
	{
		if (UObject* CurrentAsset = Asset.GetValue(Context.GetVariablesOwner()))
		{
			if (FUAFAnimNodePtr CurrentNode = FUAFAnimNodeFactory::CreateUAFAnimNodeFromObject(CurrentAsset, Context))
			{
				return CurrentNode;
			}
		}
		
		return MakeAnimNode<FUAFNullPoseNode>(Context);
	}

	return MakeAnimNode<FUAFAssetPlayerNode>(Context, *this);
}
}
