// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SamplerNodes/DataflowRandomSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowSamplerFunctions.h"
#include "Dataflow/DataflowNodeFactory.h"

FBox FDataflowRandomFloatSampler::GetRenderBounds() const
{
	return FBox(FVector(-50.0), FVector(50.0));
}

void FDataflowRandomFloatSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	const int32 NumSamples = FMath::Min(Positions.Num(), OutValues.Num());
	
	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		OutValues[Index] = UE::Dataflow::Sampler::FRandom(FVector(Positions[Index]), Min, Max, Seed);
	}
}

FDataflowRandomFloatSamplerNode::FDataflowRandomFloatSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&RandomSampler.Seed, GET_MEMBER_NAME_CHECKED(FDataflowRandomFloatSampler, Seed));
	RegisterInputConnection(&RandomSampler.Min, GET_MEMBER_NAME_CHECKED(FDataflowRandomFloatSampler, Min));
	RegisterInputConnection(&RandomSampler.Max, GET_MEMBER_NAME_CHECKED(FDataflowRandomFloatSampler, Max));
	RegisterOutputConnection(&Sampler);
}

void FDataflowRandomFloatSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Sampler))
	{
		TSharedRef<FDataflowRandomFloatSampler> Impl = MakeShared<FDataflowRandomFloatSampler>(RandomSampler);
		Impl->Seed = GetValue(Context, &RandomSampler.Seed);
		Impl->Min = GetValue(Context, &RandomSampler.Min);
		Impl->Max = GetValue(Context, &RandomSampler.Max);

		FDataflowFloatSampler OutSampler(Impl.ToSharedPtr());
		SetValue(Context, OutSampler, &Sampler);
	}
}

FBox FDataflowRandomVectorSampler::GetRenderBounds() const
{
	return FBox(FVector(-50.0), FVector(50.0));
}

void FDataflowRandomVectorSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<FVector3f> OutValues) const
{
	const int32 NumSamples = FMath::Min(Positions.Num(), OutValues.Num());

	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		OutValues[Index] = FVector3f(UE::Dataflow::Sampler::VRandom(FVector(Positions[Index]), Min, Max, Seed));
	}
}

FDataflowRandomVectorSamplerNode::FDataflowRandomVectorSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&RandomSampler.Seed, GET_MEMBER_NAME_CHECKED(FDataflowRandomVectorSampler, Seed));
	RegisterInputConnection(&RandomSampler.Min, GET_MEMBER_NAME_CHECKED(FDataflowRandomVectorSampler, Min));
	RegisterInputConnection(&RandomSampler.Max, GET_MEMBER_NAME_CHECKED(FDataflowRandomVectorSampler, Max));
	RegisterOutputConnection(&Sampler);
}

void FDataflowRandomVectorSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Sampler))
	{
		TSharedRef<FDataflowRandomVectorSampler> Impl = MakeShared<FDataflowRandomVectorSampler>(RandomSampler);
		Impl->Seed = GetValue(Context, &RandomSampler.Seed);
		Impl->Min = GetValue(Context, &RandomSampler.Min);
		Impl->Max = GetValue(Context, &RandomSampler.Max);

		FDataflowVectorSampler OutSampler(Impl.ToSharedPtr());
		SetValue(Context, OutSampler, &Sampler);
	}
}

