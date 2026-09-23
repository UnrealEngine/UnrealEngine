// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/AnimNodeResult.h"
#include "AnimNode/UAFChooserPlayerNode.h"

#include "RigUnit_EvaluateChooser.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNodeResult)

namespace UE::UAF::Chooser
{

UObject* FAnimNodeResult::ChooseObject(FChooserEvaluationContext& Context) const
{
	if (const FUAFAnimNodeDesc* NodeDataPtr = NodeData.Get().GetPtr())
	{
		if (Context.Params.Num() >= 2)
		{
			if (FUAFChooserPlayerNodeSettings* Settings = Context.Params[1].GetPtr<FUAFChooserPlayerNodeSettings>())
			{
				Settings->AnimNodeData = NodeDataPtr;
			}
		}

		if (const IUAFAnimNodeDescHasAsset* HasAsset = NodeDataPtr->FindInterface<const IUAFAnimNodeDescHasAsset>())
		{
			return HasAsset->GetAsset();
		}

		// still considered a success since we selected an FAnimNodeData, so we have to return non-null even though we don't have an Object to return
		return UObject::StaticClass();
	}

	return nullptr;
}

FAnimNodeResult::EIteratorStatus FAnimNodeResult::IterateObjects(FChooserEvaluationContext& Context, FObjectChooserIteratorCallback Callback) const
{
	if (Context.Params.Num() >= 2)
	{
		if (FUAFChooserPlayerNodeSettings* Settings = Context.Params[1].GetPtr<FUAFChooserPlayerNodeSettings>())
		{
			Settings->AnimNodeData = NodeData.Get().GetPtr();
		}
	}
	if (NodeData.IsValid())
	{
		if (const IUAFAnimNodeDescHasAsset* HasAsset = NodeData.Get()->FindInterface<IUAFAnimNodeDescHasAsset>())
		{
			return Callback.Execute(HasAsset->GetAsset());
		}
	}
	return EIteratorStatus::Continue;
}

}
