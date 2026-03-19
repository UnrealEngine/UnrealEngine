// Copyright Epic Games, Inc. All Rights Reserved.
#include "UAF/AnimNodes/UAFBlendByBoolNode.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFBlendByBoolNode)

namespace UE::UAF
{
	FUAFBlendByBoolNode::FUAFBlendByBoolNode(FUAFAnimGraphUpdateContext& Context, const FUAFBlendByBoolNodeData* InData)
		: FUAFBlendStack(Context), Data(InData)
	{
		InitializeAs<FUAFBlendByBoolNode>(Context);

		Context.GetVariablesOwner()->GetVariable(Data->Bool, bCurrentValue);

		if (bCurrentValue)
		{
			TransitionTo(Context, Data->TrueNode.Get().CreateInstance(Context));
		}
		else
		{
			TransitionTo(Context, Data->FalseNode.Get().CreateInstance(Context));
		}
	}

	void FUAFBlendByBoolNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFBlendStack::PreUpdate(Context);

		bool bNewValue = false;
		Context.GetVariablesOwner()->GetVariable(Data->Bool, bNewValue);

		UAF_TRACE_ANIMNODE_VALUE(Context, this, "Bool", bNewValue);

		if (bCurrentValue != bNewValue)
		{
			bCurrentValue = bNewValue;
			if (bCurrentValue)
			{
				TransitionTo(Context, Data->TrueNode.Get().CreateInstance(Context), Data->Transition.GetPtr());
			}
			else
			{
				TransitionTo(Context, Data->FalseNode.Get().CreateInstance(Context), Data->Transition.GetPtr());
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
		return FUAFBlendByBoolNodeData::StaticStruct();
	}

#endif


	FUAFAnimNodePtr FUAFBlendByBoolNodeData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		if (EvaluationFrequency == EBlendByBoolEvaluationFrequency::OnCreate)
		{
			bool bValue = false;
			Context.GetVariablesOwner()->GetVariable(Bool, bValue);

			if (bValue)
			{
				return TrueNode.Get().CreateInstance(Context);
			}
			else
			{
				return FalseNode.Get().CreateInstance(Context);
			}
		}
		
		return MakeAnimNode<FUAFBlendByBoolNode>(Context, this);
	}
}
