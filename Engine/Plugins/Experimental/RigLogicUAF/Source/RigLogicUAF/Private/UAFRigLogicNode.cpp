// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFRigLogicNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFRigLogicNode)

UE::UAF::FUAFAnimNodePtr FUAFRigLogicNodeDesc::CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const
{
	return UE::UAF::MakeAnimNode<UE::UAF::FUAFRigLogicNode>(Context, *this);
}

namespace UE::UAF
{
	FUAFRigLogicNode::FUAFRigLogicNode(FUAFAnimGraphUpdateContext& Context, const FUAFRigLogicNodeDesc& InData, const FUAFAnimNodePtr& Child)
		: FUAFOverlayModifierAnimNode(Context, InData)
	{
		InitializeAs<FUAFRigLogicNode>(Context);
		InitializeModifier(Context, InData, Child);

		RigLogicOp.SetLODThreshold(InData.LODThreshold);
		RigLogicOp.SetDebugOwner(this);
		SetPostAnimOp(&RigLogicOp);
	}

#if UAF_TRACE_ENABLED
	FString FUAFRigLogicNode::GetDebugName() const
	{
		return TEXT("RigLogic");
	}

	UStruct* FUAFRigLogicNode::GetDebugStruct() const
	{
		return FUAFRigLogicNodeDesc::StaticStruct();
	}
#endif
} // namespace UE::UAF
