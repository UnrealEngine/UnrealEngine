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
}
