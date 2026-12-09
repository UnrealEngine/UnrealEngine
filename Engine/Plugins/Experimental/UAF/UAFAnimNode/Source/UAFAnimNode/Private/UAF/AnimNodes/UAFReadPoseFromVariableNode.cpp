// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodes/UAFReadPoseFromVariableNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAFAssetInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFReadPoseFromVariableNode)

namespace UE::UAF
{
	FUAFAnimNodePtr FUAFReadPoseFromVariableNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFReadPoseFromVariableNode>(Context, *this);
	}

	FUAFReadPoseFromVariableNode::FUAFReadPoseFromVariableNode(FUAFAnimGraphUpdateContext& Context, const FUAFReadPoseFromVariableNodeDesc& InDesc)
	: FUAFAnimNode(Context)
	, NodeDesc(InDesc)
	{
		InitializeAs<FUAFReadPoseFromVariableNode>(Context);
		
		ReadPoseAnimOp.SetDebugOwner(this);
		SetPostAnimOp(&ReadPoseAnimOp);
	}

	void FUAFReadPoseFromVariableNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		// Cleared every update - a variable that fails to resolve must not leave the op reading through a stale pointer.
		ReadPoseAnimOp.SetPoseVariable(nullptr);
		FallbackVariableValue.SetAsRefPose();

		if (NodeDesc.PoseVariable.IsNone())
		{
			return;
		}

		FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
		if (VariablesOwner == nullptr)
		{
			return;
		}

		// Variable access is update-phase only, so the variable is resolved here and read during evaluation.
		// A Write Pose To Variable evaluated earlier in the same pass is then seen by this node.
		const EPropertyBagResult Result = VariablesOwner->ReadVariable<FUAFValueBundle>(NodeDesc.PoseVariable, [this](const FUAFValueBundle& PoseVariable)
			{
				ReadPoseAnimOp.SetPoseVariable(&PoseVariable);
			});

		// ReadVariable cannot reach Input variables, or Output variables without live storage.
		// Nothing inside UAF writes those during the pass, so a copy taken now is current.
		if (Result != EPropertyBagResult::Success && VariablesOwner->GetVariable<FUAFValueBundle>(NodeDesc.PoseVariable, FallbackVariableValue) == EPropertyBagResult::Success)
		{
			ReadPoseAnimOp.SetPoseVariable(&FallbackVariableValue);
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFReadPoseFromVariableNode::GetDebugName() const
	{
		return FString::Printf(TEXT("Read Pose From Variable: %s"), *NodeDesc.PoseVariable.GetName().ToString());
	}

	UStruct* FUAFReadPoseFromVariableNode::GetDebugStruct() const
	{
		return FUAFReadPoseFromVariableNodeDesc::StaticStruct();
	}
#endif
}
