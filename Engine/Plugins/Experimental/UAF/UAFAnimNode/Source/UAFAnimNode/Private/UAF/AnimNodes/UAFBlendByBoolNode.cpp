// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFBlendByBoolNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAFAssetInstance.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFBlendByBoolNode)

namespace UE::UAF
{
FUAFBlendByBoolNode::FUAFBlendByBoolNode(FUAFAnimGraphUpdateContext& Context, const FUAFBlendByBoolNodeDesc& InDesc)
	: FUAFBlendStackNode(Context)
	, Desc(InDesc)
{
	InitializeAs<FUAFBlendByBoolNode>(Context);

	// Read the initial bool value, preferring a binding over the data's literal value.
	bCurrentValue = Desc.BoolValue.GetValue(Context.GetVariablesOwner());

	if (bCurrentValue)
	{
		if (Desc.TrueNode.IsValid())
		{
			TransitionTo(Context, Desc.TrueNode.Get()->CreateInstance(Context));
		}
	}
	else
	{
		if (Desc.FalseNode.IsValid())
		{
			TransitionTo(Context, Desc.FalseNode.Get()->CreateInstance(Context));
		}
	}
}

void FUAFBlendByBoolNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	FUAFBlendStackNode::PreUpdate(Context);

	bool bNewValue = Desc.BoolValue.GetValue(Context.GetVariablesOwner());

	UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Bool", bNewValue);

	if (bCurrentValue != bNewValue)
	{
		bCurrentValue = bNewValue;
		if (bCurrentValue)
		{
			if (Desc.TrueNode.IsValid())
			{
				TransitionTo(Context, Desc.TrueNode.Get()->CreateInstance(Context), Desc.Transition.GetPtr());
			}
		}
		else
		{
			if (Desc.FalseNode.IsValid())
			{
				TransitionTo(Context, Desc.FalseNode.Get()->CreateInstance(Context), Desc.Transition.GetPtr());
			}
		}
	}

	ValidateSingleChild();
}

#if UAF_TRACE_ENABLED

FString FUAFBlendByBoolNode::GetDebugName() const
{
	static FString BlendByBoolName("Blend By Bool");
	return BlendByBoolName;
}

UStruct* FUAFBlendByBoolNode::GetDebugStruct() const
{
	return FUAFBlendByBoolNodeDesc::StaticStruct();
}

#endif


FUAFAnimNodePtr FUAFBlendByBoolNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	if (EvaluationFrequency == EBlendStackEvaluationFrequency::OnCreate || !BoolValue.HasBinding())
	{
		bool bValue = BoolValue.GetValue(Context.GetVariablesOwner());

		if (bValue)
		{
			if (TrueNode.IsValid())
			{
				return TrueNode.Get()->CreateInstance(Context);
			}
		}
		else
		{
			if (FalseNode.IsValid())
			{
				return FalseNode.Get()->CreateInstance(Context);
			}
		}

		// The selected branch has no node.
		return MakeAnimNode<FUAFNullPoseNode>(Context);
	}

	return MakeAnimNode<FUAFBlendByBoolNode>(Context, *this);
}
}
