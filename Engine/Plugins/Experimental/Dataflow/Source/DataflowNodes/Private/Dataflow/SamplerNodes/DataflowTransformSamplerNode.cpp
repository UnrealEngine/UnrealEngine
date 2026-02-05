// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/SamplerNodes/DataflowTransformSamplerNode.h"
#include "Dataflow/DataflowNodeFactory.h"

namespace UE::Dataflow
{
	void RegisterTransformValueSamplerNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowTransformValueSamplerNode);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FDataflowTransformValueSampler::Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const
{
	if (const FDataflowValueSampler* SamplerPtr = Sampler.GetPtr())
	{
		TArray<FVector3f> TransformedPositions;
		TransformedPositions.SetNumUninitialized(Positions.Num());
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			TransformedPositions[Index] = FVector3f(Transform.InverseTransformPosition(FVector(Positions[Index])));
		}
		SamplerPtr->Sample(TransformedPositions, OutValues);
	}
}

FDataflowTransformValueSamplerNode::FDataflowTransformValueSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&TransformSampler.Transform, GET_MEMBER_NAME_CHECKED(FDataflowTransformValueSampler, Transform));
	RegisterInputConnection(&Sampler);
	RegisterOutputConnection(&TransformSampler);
}

void FDataflowTransformValueSamplerNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&TransformSampler))
	{
		FDataflowTransformValueSampler OutTransformSampler;
		OutTransformSampler.Transform = GetValue(Context, &TransformSampler.Transform);
		OutTransformSampler.Sampler = GetValue(Context, &Sampler).GetTypedInstancedStruct<FDataflowValueSampler>();
		SetValue(Context, OutTransformSampler, &TransformSampler);
	}
}
