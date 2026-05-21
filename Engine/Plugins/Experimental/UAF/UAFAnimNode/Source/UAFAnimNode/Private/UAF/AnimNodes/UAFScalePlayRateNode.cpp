// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFScalePlayRateNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFScalePlayRateNode)

namespace UE::UAF
{
	FUAFScalePlayRateNode::FUAFScalePlayRateNode(FUAFAnimGraphUpdateContext& Context, const FUAFScalePlayRateNodeDesc& Data)
		: FUAFModifierAnimNode(Context)
		, PlayRateMultiplier(Data.PlayRateMultiplier)
	{
		InitializeAs<FUAFScalePlayRateNode>(Context);
		InitializeModifier(Context, Data);
	}

	void FUAFScalePlayRateNode::SetPlayRate(float PlayRate)
	{
		PlayRateMultiplier.ClearBinding();
		PlayRateMultiplier.SetConstantValue(PlayRate);
	}

	void FUAFScalePlayRateNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		float Multiplier = PlayRateMultiplier.GetValue(Context.GetVariablesOwner());
		UAF_TRACE_ANIMNODE_VALUE(Context, this, "PlayRateMultiplier", Multiplier);
		Context.PushPlayRate(Multiplier);
	}

	void FUAFScalePlayRateNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		Context.PopPlayRate();
	}

#if UAF_TRACE_ENABLED
	FString FUAFScalePlayRateNode::GetDebugName() const
	{
		static FString Name("Scale Play Rate");
		return Name;
	}

	UStruct* FUAFScalePlayRateNode::GetDebugStruct() const
	{
		return FUAFScalePlayRateNodeDesc::StaticStruct();
	}
#endif

	FUAFAnimNodePtr FUAFScalePlayRateNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFScalePlayRateNode>(Context, *this);
	}
}
