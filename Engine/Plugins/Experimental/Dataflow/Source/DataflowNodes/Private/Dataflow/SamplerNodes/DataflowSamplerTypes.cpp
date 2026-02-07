// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/DataflowAnyTypeRegistry.h"

FDataflowFloatSampler::FDataflowFloatSampler(const TSharedPtr<const FDataflowFloatSamplerBase>& InImpl)
	: Impl(InImpl)
{
}

void FDataflowFloatSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	if (Impl)
	{
		Impl->Sample(Positions, OutValues);
	}
}
FBox FDataflowFloatSampler::GetRenderBounds() const
{
	if (Impl)
	{
		return Impl->GetRenderBounds();
	}
	return FDataflowFloatSamplerBase::GetRenderBounds();
}
