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
	, AssetInstance(InAsset, Context.GetVariablesOwner())
{
	InitializeAs<FUAFAnimTreeNode>(Context);

	if (Asset)
	{
		if (Asset->NodeDesc.IsValid())
		{
			// Construct the subtree inside our variable scope
			Context.PushVariablesOwner(&AssetInstance);
			AddChild(Asset->NodeDesc.Get()->CreateInstance(Context));
			Context.PopVariablesOwner();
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

FUAFAnimTreeNode::~FUAFAnimTreeNode()
{
	// Ensure children are deleted before AssetInstance they may have references to (eg as the Host of their own)
	ResetChildren();
}

void FUAFAnimTreeNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
{
	FUAFAnimTreeNode* That = static_cast<FUAFAnimTreeNode*>(This);
	Collector.AddReferencedObject(That->Asset);
	Collector.AddPropertyReferencesWithStructARO(FUAFAssetInstance::StaticStruct(), &That->AssetInstance);
}

void FUAFAnimTreeNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
#if WITH_EDITOR
	if (Asset && CompileCounter != Asset->GetCompileCounter())
	{
		CompileCounter = Asset->GetCompileCounter();
		// Anim Tree has been recompiled 
		ResetChildren();

		// The recompiled asset's variable bags have a new layout, so the instance is rebuilt too
		AssetInstance.InitializeFromAsset(Asset, Context.GetVariablesOwner());

		if (Asset->NodeDesc.IsValid())
		{
			Context.PushVariablesOwner(&AssetInstance);
			AddChild(Asset->NodeDesc.Get()->CreateInstance(Context));
			Context.PopVariablesOwner();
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

	Context.PushVariablesOwner(&AssetInstance);
	
	TRACE_UAF_VARIABLES(&AssetInstance, Context.GetHostObject());
}

void FUAFAnimTreeNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
{
	FUAFAnimNode::PostUpdate(Context);
	Context.PopVariablesOwner();
}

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
