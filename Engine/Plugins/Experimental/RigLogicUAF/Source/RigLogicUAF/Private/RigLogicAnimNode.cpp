// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigLogicAnimNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigLogicAnimNode)

UE::UAF::FUAFAnimNodePtr FRigLogicAnimNodeData::CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const
{
	return UE::UAF::MakeAnimNode<UE::UAF::FRigLogicAnimNode>(Context, *this);
}

namespace UE::UAF
{
	FRigLogicAnimNode::FRigLogicAnimNode(FUAFAnimGraphUpdateContext& Context, const FRigLogicAnimNodeData& InData)
		: FUAFModifierAnimNode(Context)
	{
		InitializeAs<FRigLogicAnimNode>(Context);
		InitializeModifier(Context, InData);

		RigLogicOp.SetLODThreshold(InData.LODThreshold);
		RigLogicOp.SetDebugOwner(this);
		SetPostAnimOp(&RigLogicOp);
	}

#if UAF_TRACE_ENABLED
	FString FRigLogicAnimNode::GetDebugName() const
	{
		return TEXT("RigLogic");
	}

	UStruct* FRigLogicAnimNode::GetDebugStruct() const
	{
		return FRigLogicAnimNodeData::StaticStruct();
	}
#endif
} // namespace UE::UAF
