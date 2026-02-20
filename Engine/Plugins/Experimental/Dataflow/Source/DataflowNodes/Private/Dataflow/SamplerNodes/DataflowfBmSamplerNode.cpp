// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SamplerNodes/DataflowfBmSamplerNode.h"
#include "Dataflow/SamplerNodes/DataflowSamplerFunctions.h"
#include "Dataflow/DataflowNodeFactory.h"

FBox FDataflowfBmFloatSampler::GetRenderBounds() const
{
	return FBox(FVector(-50.0), FVector(50.0));
}

void FDataflowfBmFloatSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	if (Positions.Num() == OutValues.Num())
	{
		for (int32 Index = 0; Index < OutValues.Num(); ++Index)
		{
			OutValues[Index] = UE::Dataflow::Sampler::fBm(FVector(Positions[Index]),
				Amplitude,
				Frequency,
				Offset,
				Octaves,
				Lacunarity,
				Gain);
		}
	}
	else	
	{
		for (int32 Index = 0; Index < OutValues.Num(); ++Index)
		{
			OutValues[Index] = 0;
		}
	}
}


FDataflowfBmFloatSamplerNode::FDataflowfBmFloatSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&fBmSampler.Amplitude, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Amplitude));
	RegisterInputConnection(&fBmSampler.Frequency, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Frequency));
	RegisterInputConnection(&fBmSampler.Offset, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Offset));
	RegisterInputConnection(&fBmSampler.Octaves, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Octaves));
	RegisterInputConnection(&fBmSampler.Lacunarity, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Lacunarity));
	RegisterInputConnection(&fBmSampler.Gain, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Gain));
	RegisterOutputConnection(&Sampler);
}

void FDataflowfBmFloatSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Sampler))
	{
		TSharedRef<FDataflowfBmFloatSampler> Impl = MakeShared<FDataflowfBmFloatSampler>(fBmSampler);
		Impl->Amplitude = GetValue(Context, &fBmSampler.Amplitude);
		Impl->Frequency = GetValue(Context, &fBmSampler.Frequency);
		Impl->Offset = GetValue(Context, &fBmSampler.Offset);
		Impl->Octaves = GetValue(Context, &fBmSampler.Octaves);
		Impl->Lacunarity = GetValue(Context, &fBmSampler.Lacunarity);
		Impl->Gain = GetValue(Context, &fBmSampler.Gain);

		FDataflowFloatSampler OutSampler(Impl.ToSharedPtr());
		SetValue(Context, OutSampler, &Sampler);
	}
}

FBox FDataflowfBmVectorSampler::GetRenderBounds() const
{
	return FBox(FVector(-50.0), FVector(50.0));
}

void FDataflowfBmVectorSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<FVector3f> OutValues) const
{
	if (Positions.Num() == OutValues.Num())
	{
		for (int32 Index = 0; Index < OutValues.Num(); ++Index)
		{
			OutValues[Index] = FVector3f(UE::Dataflow::Sampler::VfBm(FVector(Positions[Index]),
				Amplitude,
				Frequency,
				Offset,
				Octaves,
				Lacunarity,
				Gain));
		}
	}
	else
	{
		for (int32 Index = 0; Index < OutValues.Num(); ++Index)
		{
			OutValues[Index] = FVector3f(0.f);
		}
	}
}

FDataflowfBmVectorSamplerNode::FDataflowfBmVectorSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&fBmSampler.Amplitude, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Amplitude));
	RegisterInputConnection(&fBmSampler.Frequency, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Frequency));
	RegisterInputConnection(&fBmSampler.Offset, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Offset));
	RegisterInputConnection(&fBmSampler.Octaves, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Octaves));
	RegisterInputConnection(&fBmSampler.Lacunarity, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Lacunarity));
	RegisterInputConnection(&fBmSampler.Gain, GET_MEMBER_NAME_CHECKED(FDataflowfBmFloatSampler, Gain));
	RegisterOutputConnection(&Sampler);
}

void FDataflowfBmVectorSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Sampler))
	{
		TSharedRef<FDataflowfBmVectorSampler> Impl = MakeShared<FDataflowfBmVectorSampler>(fBmSampler);
		Impl->Amplitude = GetValue(Context, &fBmSampler.Amplitude);
		Impl->Frequency = GetValue(Context, &fBmSampler.Frequency);
		Impl->Offset = GetValue(Context, &fBmSampler.Offset);
		Impl->Octaves = GetValue(Context, &fBmSampler.Octaves);
		Impl->Lacunarity = GetValue(Context, &fBmSampler.Lacunarity);
		Impl->Gain = GetValue(Context, &fBmSampler.Gain);

		FDataflowVectorSampler OutSampler(Impl.ToSharedPtr());
		SetValue(Context, OutSampler, &Sampler);
	}
}

