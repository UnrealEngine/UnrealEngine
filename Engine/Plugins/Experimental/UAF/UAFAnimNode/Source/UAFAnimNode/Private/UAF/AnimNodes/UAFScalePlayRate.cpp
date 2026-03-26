// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFScalePlayRate.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFScalePlayRate)

namespace UE::UAF
{
	FUAFScalePlayRate::FUAFScalePlayRate(FUAFAnimGraphUpdateContext& Context, const FUAFScalePlayRateData& Data)
		: FUAFAnimNode(Context)
		, PlayRateMultiplier(Data.PlayRateMultiplier)
	{
		InitializeAs<FUAFScalePlayRate>(Context);

		if (const FUAFAnimNodeData* ChildData = Data.Child.GetPtr())
		{
			if (FUAFAnimNodePtr Child = ChildData->CreateInstance(Context))
			{
				AddChild(MoveTemp(Child));
			}
		}

		if (!HasChildren())
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void FUAFScalePlayRate::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		float Multiplier = PlayRateMultiplier.GetValue(Context.GetVariablesOwner());
		UAF_TRACE_ANIMNODE_VALUE(Context, this, "PlayRateMultiplier", Multiplier);
		Context.PushPlayRate(Multiplier);
	}

	void FUAFScalePlayRate::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		Context.PopPlayRate();
	}


#if UAF_TRACE_ENABLED
	FString FUAFScalePlayRate::GetDebugName() const
	{
		static FString Name("Scale Play Rate");
		return Name;
	}

	UStruct* FUAFScalePlayRate::GetDebugStruct() const
	{
		return FUAFScalePlayRateData::StaticStruct();
	}
#endif

	FUAFAnimNodePtr FUAFScalePlayRateData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFScalePlayRate>(Context, *this);
	}
}
