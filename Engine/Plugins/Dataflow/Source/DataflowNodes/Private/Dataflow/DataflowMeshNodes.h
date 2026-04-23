// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "CoreMinimal.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Dataflow/DataflowSelection.h"
#include "Dataflow/DataflowMesh.h"
#include "Dataflow/DataflowNode.h"

#include "DataflowMeshNodes.generated.h"

/**
 * Displace mesh vertices by a sampler
 * If the connected sampler is a VectorSampler, the selected vertices will be displaced by the sampled vector value.
 * If the connected sampler is a FloatSampler, the selected vertices will be displaced along the vertex normal by the sampled float value.
 */
USTRUCT()
struct FDisplaceDataflowMeshDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDisplaceDataflowMeshDataflowNode, "DisplaceDataflowMesh", "DataflowMesh|Transform", "")

private:
	/** Output mesh */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Mesh", DataflowIntrinsic))
	TObjectPtr<UDataflowMesh> Mesh;

	UPROPERTY(meta = (DataflowInput))
	FDataflowVertexSelection Selection;

	/** Vector sampler to displace vertices */
	UPROPERTY(meta = (DataflowInput))
	FDataflowSamplerTypes Sampler;

	/**  */
	UPROPERTY(EditAnywhere, Category = "Normals", DisplayName = "Recompute Vertex Normals")
	bool bRecomputeNormals = true;

public:
	FDisplaceDataflowMeshDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

namespace UE::Dataflow
{
	void DataflowMeshNodes();
}

