// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowEngine.h"

#include "SubdivideMeshDataflowNodes.generated.h"

class UDataflowMesh;

/**
 * Apply Catmull-Clark subdivision to a DataflowMesh using its polygroups as the control cage.
 * The subdivision is editor-only; in non-editor builds the input mesh is passed through unchanged.
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FSubdivideMeshCatmullClarkDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FSubdivideMeshCatmullClarkDataflowNode, "SubdivideMeshCatmullClark", "Mesh|Utilities", "Polygroup OpenSubdiv")

public:
	FSubdivideMeshCatmullClarkDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

	/** DataflowMesh input/output */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Mesh", DataflowIntrinsic))
	TObjectPtr<UDataflowMesh> Mesh;

	/** Number of subdivision levels to apply */
	UPROPERTY(EditAnywhere, Category = Options, meta = (DataflowInput, ClampMin = 1, ClampMax = 6))
	int32 Subdivisions = 1;

	/** If true, use the mesh's default polygroup layer. If false, uses the extended polygroup layer at ExtendedLayerIndex. */
	UPROPERTY(EditAnywhere, Category = Options)
	bool bDefaultLayer = true;

	/** Index of the extended polygroup layer to use when bDefaultLayer is false */
	UPROPERTY(EditAnywhere, Category = Options, meta = (EditCondition = "!bDefaultLayer", ClampMin = 0))
	int32 ExtendedLayerIndex = 0;
};

namespace UE::Dataflow
{
	void RegisterSubdivideMeshDataflowNodes();
}
