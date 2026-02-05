// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"

#include "DataflowTransformSamplerNode.generated.h"

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT()
struct FDataflowTransformValueSampler : public FDataflowValueSampler
{
	GENERATED_BODY();

	virtual ~FDataflowTransformValueSampler() override = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const override;

public:
	/** Transform to transform the points into a different space */
	UPROPERTY(EditAnywhere, Category = Transform, meta = (DataflowInput))
	FTransform Transform;

	/** Sampler to send the transformed point to */
	UPROPERTY()
	TInstancedStruct<FDataflowValueSampler> Sampler;
};

/**
 * Output a transform sampler 
 */
USTRUCT()
struct FDataflowTransformValueSamplerNode : public FDataflowNode
{
	GENERATED_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowTransformValueSamplerNode, "Transform Sampler", "Samplers", "Offset Translation Rotation Scale Space points")

public:
	FDataflowTransformValueSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	UPROPERTY(meta = (DataflowInput))
	FDataflowValueSamplerTypes Sampler;

	UPROPERTY(EditAnywhere, Category = Sampler, meta = (DataflowOutput, ShowOnlyInnerProperties))
	FDataflowTransformValueSampler TransformSampler;

	void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

namespace UE::Dataflow
{
	void RegisterTransformValueSamplerNodes();
}