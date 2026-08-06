// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF
{

FUAFAnimNodePtr FUAFAnimTreeNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeAnimNode<FUAFAnimTreeNode>(Context, AnimTree);
}

void* FUAFAnimTreeNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id)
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
	}

	if (GetNumChildren() == 0)
	{
		// No child set, output a null pose
		SetPostAnimOp(FUAFNullAnimOp::Get());
	}
}

void FUAFAnimTreeNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(static_cast<FUAFAnimTreeNode*>(This)->Asset);
}

#if UAF_TRACE_ENABLED
	
void FUAFAnimTreeNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	// Trace the asset on the node so asset-based nodes consistently surface their "Asset" row in the rewind debugger.
	UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", Asset);
}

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
