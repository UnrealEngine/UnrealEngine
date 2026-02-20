// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SamplerNodes/DataflowPerlinNoiseSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowSamplerFunctions.h"
#include "Dataflow/DataflowNodeFactory.h"

FBox FDataflowPerlinNoiseFloatSampler::GetRenderBounds() const
{
	return FBox(FVector(-50.0), FVector(50.0));
}

void FDataflowPerlinNoiseFloatSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	const int32 NumSamples = FMath::Min(Positions.Num(), OutValues.Num());
	
	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		OutValues[Index] = Amplitude * UE::Dataflow::Sampler::SPerlinNoise(Frequency * FVector(Positions[Index]) + Offset);
	}	
}


FDataflowPerlinNoiseFloatSamplerNode::FDataflowPerlinNoiseFloatSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&PerlinNoiseSampler.Amplitude, GET_MEMBER_NAME_CHECKED(FDataflowPerlinNoiseFloatSampler, Amplitude));
	RegisterInputConnection(&PerlinNoiseSampler.Frequency, GET_MEMBER_NAME_CHECKED(FDataflowPerlinNoiseFloatSampler, Frequency));
	RegisterInputConnection(&PerlinNoiseSampler.Offset, GET_MEMBER_NAME_CHECKED(FDataflowPerlinNoiseFloatSampler, Offset));
	RegisterOutputConnection(&Sampler);
}

void FDataflowPerlinNoiseFloatSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Sampler))
	{
		TSharedRef<FDataflowPerlinNoiseFloatSampler> Impl = MakeShared<FDataflowPerlinNoiseFloatSampler>(PerlinNoiseSampler);
		Impl->Amplitude = GetValue(Context, &PerlinNoiseSampler.Amplitude);
		Impl->Frequency = GetValue(Context, &PerlinNoiseSampler.Frequency);
		Impl->Offset = GetValue(Context, &PerlinNoiseSampler.Offset);

		FDataflowFloatSampler OutSampler(Impl.ToSharedPtr());
		SetValue(Context, OutSampler, &Sampler);
	}
}

FBox FDataflowPerlinNoiseVectorSampler::GetRenderBounds() const
{
	return FBox(FVector(-50.0), FVector(50.0));
}

void FDataflowPerlinNoiseVectorSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<FVector3f> OutValues) const
{
	const int32 NumSamples = FMath::Min(Positions.Num(), OutValues.Num());

	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		OutValues[Index] = Amplitude * FVector3f(UE::Dataflow::Sampler::VPerlinNoise(Frequency * FVector(Positions[Index]) + Offset));
	}
}

FDataflowPerlinNoiseVectorSamplerNode::FDataflowPerlinNoiseVectorSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&PerlinNoiseSampler.Amplitude, GET_MEMBER_NAME_CHECKED(FDataflowPerlinNoiseVectorSampler, Amplitude));
	RegisterInputConnection(&PerlinNoiseSampler.Frequency, GET_MEMBER_NAME_CHECKED(FDataflowPerlinNoiseVectorSampler, Frequency));
	RegisterInputConnection(&PerlinNoiseSampler.Offset, GET_MEMBER_NAME_CHECKED(FDataflowPerlinNoiseVectorSampler, Offset));
	RegisterOutputConnection(&Sampler);
}

void FDataflowPerlinNoiseVectorSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Sampler))
	{
		TSharedRef<FDataflowPerlinNoiseVectorSampler> Impl = MakeShared<FDataflowPerlinNoiseVectorSampler>(PerlinNoiseSampler);
		Impl->Amplitude = GetValue(Context, &PerlinNoiseSampler.Amplitude);
		Impl->Frequency = GetValue(Context, &PerlinNoiseSampler.Frequency);
		Impl->Offset = GetValue(Context, &PerlinNoiseSampler.Offset);

		FDataflowVectorSampler OutSampler(Impl.ToSharedPtr());
		SetValue(Context, OutSampler, &Sampler);
	}
}

