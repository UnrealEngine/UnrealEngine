// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SamplerNodes/DataflowGradientSamplerNode.h"
#include "Dataflow/DataflowNodeFactory.h"

namespace UE::Dataflow
{
	void RegisterGradientValueSamplerNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowLinearGradientValueSamplerNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowRadialGradientValueSamplerNode);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FDataflowLinearGradientValueSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	const FVector3f GradientDirection = EndPoint - StartPoint;
	const double SquareLength = GradientDirection.SquaredLength();

	if (SquareLength == UE_SMALL_NUMBER)
	{
		for (float& OutValue : OutValues)
		{
			OutValue = StartValue;
		}
		return;
	}

	const float InvSquareLength = 1.f / SquareLength;

	const int32 NumSamples = FMath::Min(Positions.Num(), OutValues.Num());
	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		const FVector3f LocalPosition = Positions[Index] - StartPoint;
		const float Alpha = LocalPosition.Dot(GradientDirection) * InvSquareLength;
		const float Value = FMath::Lerp(StartValue, EndValue, Alpha);
		OutValues[Index] = (bClamp)
			? FMath::Clamp(Value, FMath::Min(StartValue, EndValue), FMath::Max(StartValue, EndValue))
			: Value;
	}
}

FDataflowLinearGradientValueSamplerNode::FDataflowLinearGradientValueSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Gradient.StartPoint, GET_MEMBER_NAME_CHECKED(FDataflowLinearGradientValueSampler, StartPoint));
	RegisterInputConnection(&Gradient.StartValue, GET_MEMBER_NAME_CHECKED(FDataflowLinearGradientValueSampler, StartValue));
	RegisterInputConnection(&Gradient.EndPoint, GET_MEMBER_NAME_CHECKED(FDataflowLinearGradientValueSampler, EndPoint));
	RegisterInputConnection(&Gradient.EndValue, GET_MEMBER_NAME_CHECKED(FDataflowLinearGradientValueSampler, EndValue));
	RegisterInputConnection(&Gradient.bClamp, GET_MEMBER_NAME_CHECKED(FDataflowLinearGradientValueSampler, bClamp));
	RegisterOutputConnection(&Gradient);
}

void FDataflowLinearGradientValueSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Gradient))
	{
		FDataflowLinearGradientValueSampler OutGradient;
		OutGradient.StartPoint = GetValue(Context, &Gradient.StartPoint, Gradient.StartPoint);
		OutGradient.StartValue = GetValue(Context, &Gradient.StartValue, Gradient.StartValue);
		OutGradient.EndPoint = GetValue(Context, &Gradient.EndPoint, Gradient.EndPoint);
		OutGradient.EndValue = GetValue(Context, &Gradient.EndValue, Gradient.EndValue);
		OutGradient.bClamp = GetValue(Context, &Gradient.bClamp, Gradient.bClamp);
		SetValue(Context, OutGradient, &Gradient);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FDataflowRadialGradientValueSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	if (Radius == UE_SMALL_NUMBER)
	{
		for (float& OutValue : OutValues)
		{
			OutValue = EdgeValue;
		}
		return;
	}

	const float InvRadius = 1.f / Radius;

	const int32 NumSamples = FMath::Min(Positions.Num(), OutValues.Num());
	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		const FVector3f GradientVector = Positions[Index] - Center;
		const float Alpha = GradientVector.Size() * InvRadius;

		const float Value = FMath::Lerp(CenterValue, EdgeValue, Alpha);
		OutValues[Index] = (bClamp)
			? FMath::Clamp(Value, FMath::Min(CenterValue, EdgeValue), FMath::Max(CenterValue, EdgeValue))
			: Value;
	}
}

FDataflowRadialGradientValueSamplerNode::FDataflowRadialGradientValueSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Gradient.Center, GET_MEMBER_NAME_CHECKED(FDataflowRadialGradientValueSampler, Center));
	RegisterInputConnection(&Gradient.Radius, GET_MEMBER_NAME_CHECKED(FDataflowRadialGradientValueSampler, Radius));
	RegisterInputConnection(&Gradient.CenterValue, GET_MEMBER_NAME_CHECKED(FDataflowRadialGradientValueSampler, CenterValue));
	RegisterInputConnection(&Gradient.EdgeValue, GET_MEMBER_NAME_CHECKED(FDataflowRadialGradientValueSampler, EdgeValue));
	RegisterInputConnection(&Gradient.bClamp, GET_MEMBER_NAME_CHECKED(FDataflowRadialGradientValueSampler, bClamp));
	RegisterOutputConnection(&Gradient);
}

void FDataflowRadialGradientValueSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Gradient))
	{
		FDataflowRadialGradientValueSampler OutGradient;
		OutGradient.Center = GetValue(Context, &Gradient.Center, Gradient.Center);
		OutGradient.Radius = GetValue(Context, &Gradient.Radius, Gradient.Radius);
		OutGradient.CenterValue = GetValue(Context, &Gradient.CenterValue, Gradient.CenterValue);
		OutGradient.EdgeValue = GetValue(Context, &Gradient.EdgeValue, Gradient.EdgeValue);
		OutGradient.bClamp = GetValue(Context, &Gradient.bClamp, Gradient.bClamp);
		SetValue(Context, OutGradient, &Gradient);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


