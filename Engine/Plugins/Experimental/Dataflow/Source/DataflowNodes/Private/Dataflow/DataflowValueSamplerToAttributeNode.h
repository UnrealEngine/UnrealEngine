// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Dataflow/DataflowCollectionAddScalarVertexPropertyNode.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"

#include "DataflowValueSamplerToAttributeNode.generated.h"

/**
* Use a value sampler to generate the value of an attribute
*/
USTRUCT()
struct FDataflowValueSamplerToAttributeNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowValueSamplerToAttributeNode, "ValueSamplerToAttribute", "Dataflow", "Transfer Generate")

public:
	FDataflowValueSamplerToAttributeNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	/** Collection to set the attribute data to */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = Collection))
	FManagedArrayCollection Collection;

	/** Sampler to use to set the value of the attribute */
	UPROPERTY(EditAnywhere, Category = Source, meta = (DataflowInput))
	FDataflowValueSamplerTypes Sampler;

	/** Name of the attribute to set the value on */
	UPROPERTY(EditAnywhere, Category = Target, meta = (DataflowInput))
	FString AttributeName;

	/** Vertex group to use */
	UPROPERTY(EditAnywhere, Category = Target)
	FScalarVertexPropertyGroup VertexGroup;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	virtual FAttributeKey GetVertexAttributeToVisualize(UE::Dataflow::FContext& Context, const FName OutputName, const FName RenderGroup) const override;
};

namespace UE::Dataflow
{
	void RegisterValueSamplerToAttributeNodes();
}

