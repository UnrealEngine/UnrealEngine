// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFAssetTraceInfo.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF
{

FUAFAnimNodePtr FUAFAnimTreeNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeAnimNode<FUAFAnimTreeNode>(Context, AnimTree);
}

void* FUAFAnimTreeNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
{
	if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDescHasAsset*>(this);
	}
	
	return nullptr;
}

UObject* FUAFAnimTreeNodeDesc::GetAsset() const
{
	return AnimTree;
}

FName FUAFAnimTreeNodeDesc::GetAssetPropertyName() const
{
	return GET_MEMBER_NAME_CHECKED(FUAFAnimTreeNodeDesc, AnimTree);
}

FUAFAnimTreeNode::FUAFAnimTreeNode(FUAFAnimGraphUpdateContext& Context, const UUAFAnimTree* InAsset)
	: FUAFAnimNode(Context)
	, Asset(InAsset)
{
	InitializeAs<FUAFAnimTreeNode>(Context);

	if (Asset)
	{
		if (Asset->NodeDesc.IsValid())
		{
			AddChild(Asset->NodeDesc.Get()->CreateInstance(Context));
		}
		
#if WITH_EDITOR
		CompileCounter = InAsset->GetCompileCounter();
#endif
	}

	if (GetNumChildren() == 0)
	{
		AddChild(MakeAnimNode<FUAFNullPoseNode>(Context));
	}
}

void FUAFAnimTreeNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(static_cast<FUAFAnimTreeNode*>(This)->Asset);
}

#if UAF_TRACE_ENABLED || WITH_EDITOR
	
void FUAFAnimTreeNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
#if WITH_EDITOR
	if (Asset && CompileCounter != Asset->GetCompileCounter())
	{
		CompileCounter = Asset->GetCompileCounter();
		// Anim Tree has been recompiled, reinstantiate 
		ResetChildren();
		if (Asset->NodeDesc.IsValid())
		{
			AddChild(Asset->NodeDesc.Get()->CreateInstance(Context));
		}			
		else
		{
			AddChild(MakeAnimNode<FUAFNullPoseNode>(Context));
		}
	}
#endif // WITH_EDITOR
	
	// Trace the asset on the node so asset-based nodes consistently surface their "Asset" row in the rewind
	// debugger, and list it in the asset info track.
	UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", FConstStructView::Make(FUAFAssetTraceInfo(Asset)));
	UAF_TRACE_ASSETINFO(Context, GetDebugInstanceId(), Asset, Context.GetTotalWeight(), "Asset");

}
#endif // UAF_TRACE_ENABLED || WITH_EDITOR

#if UAF_TRACE_ENABLED
FString FUAFAnimTreeNode::GetDebugName() const
{
	static FString AnimTreeNodeName("Anim Tree");
	if (Asset)
	{
		return Asset->UObject::GetName();
	}
	return AnimTreeNodeName;
}

UStruct* FUAFAnimTreeNode::GetDebugStruct() const
{
	return FUAFAnimTreeNodeDesc::StaticStruct();
}

#endif // UAF_TRACE_ENABLED

}
