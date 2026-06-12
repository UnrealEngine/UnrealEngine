// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF
{
	FUAFModifierAnimNode::FUAFModifierAnimNode(FUAFAnimGraphUpdateContext& Context)
		: FUAFAnimNode(Context)
	{
		// We reserve a child pointer to simplify the API into get/set
		AddChild(nullptr);
		SetIsModifier(true);
	}

	void FUAFModifierAnimNode::InitializeModifier(FUAFAnimGraphUpdateContext& Context, const FUAFModifierAnimNodeDesc& ModifierData)
	{
		InitializeModifier(Context, ModifierData.Input);
	}

	void FUAFModifierAnimNode::InitializeModifier(FUAFAnimGraphUpdateContext& Context, const TInstancedStruct<FUAFAnimNodeDesc>& Child)
	{
		if (const FUAFAnimNodeDesc* ChildData = Child.GetPtr())
		{
			if (FUAFAnimNodePtr ChildInstance = ChildData->CreateInstance(Context))
			{
				SetChild(MoveTemp(ChildInstance));
			}
		}

		if (!HasChild())
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void* FUAFModifierAnimNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == FUAFModifierAnimNode::InterfaceId)
		{
			return this;
		}
		
		if (HasChild())
		{
			VisitorStack.Add(GetChild());
		}
		
		return nullptr;
	}

	void FUAFModifierAnimNode::InitializeModifier(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodePtr& Child)
	{
		if (Child)
		{
			SetChild(Child);
		}
		else
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}
	
	void FUAFModifierAnimNode::SetChild(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodePtr& Child)
	{
#if DO_CHECK
		checkf(!HasUpdatedOnce(), TEXT("SetChild(..) can only be used after node construction but before any updates."));
#endif
		if (Child)
		{
			SetChild(Child);
			SetPostAnimOp(nullptr);
		}
		else
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}
}
