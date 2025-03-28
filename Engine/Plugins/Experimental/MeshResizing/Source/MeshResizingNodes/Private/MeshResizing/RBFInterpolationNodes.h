// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "MeshResizing/RBFInterpolation.h"

#include "RBFInterpolationNodes.generated.h"

class UDataflowMesh;
class UMaterialInterface;

/**
 * Sample points and generate RBF Interpolation data for a given Source mesh.
 */
USTRUCT(Meta = (MeshResizing, Experimental))
struct FGenerateRBFResizingWeightsNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FGenerateRBFResizingWeightsNode, "GenerateRBFResizingWeights", "MeshResizing", "Generate RBF Resizing Weights")

public:

	FGenerateRBFResizingWeightsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	/** The mesh to resize. This is currently unused but may be used to improve point sampling in the future. */
	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UDataflowMesh> MeshToResize;

	/** The source mesh to be sampled.*/
	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UDataflowMesh> SourceMesh;

	/** The calculated interpolation points and RBF weights */
	UPROPERTY(meta = (DataflowOutput))
	FMeshResizingRBFInterpolationData InterpolationData;

	/** The number of interpolation points to be sampled. */
	UPROPERTY(EditAnywhere, Category = "RBF Resizing Weights", meta = (Min = 1))
	int32 NumInterpolationPoints = 1000;

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override; 
#if WITH_EDITOR
	virtual bool CanDebugDraw() const override
	{
		return true;
	}
	virtual bool CanDebugDrawViewMode(const FName& ViewModeName) const override;
	virtual void DebugDraw(UE::Dataflow::FContext& Context, IDataflowDebugDrawInterface& DataflowRenderingInterface, const FDebugDrawParameters& DebugDrawParameters) const override;
#endif
	//~ End FDataflowNode interface
};

/**
 * Apply the interpolation data calculated by GenerateRBFResizingWeights to resize a mesh.
 */
USTRUCT(Meta = (MeshResizing, Experimental))
struct FApplyRBFResizingNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FApplyRBFResizingNode, "ApplyRBFResizing", "MeshResizing", "Apply RBF Resizing")
	DATAFLOW_NODE_RENDER_TYPE("SurfaceRender", FName("UDataflowMesh"), "ResizedMesh")

public:
	FApplyRBFResizingNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	/** The mesh being resized */
	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UDataflowMesh> MeshToResize;

	/** The target mesh that corresponds with the SourceMesh used to generate the InterpolationData. Must have matching vertices with SourceMesh */
	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UDataflowMesh> TargetMesh;

	/** The pre-calculated base RBF interpolation data.*/
	UPROPERTY(meta = (DataflowInput))
	FMeshResizingRBFInterpolationData InterpolationData;

	/** The resulting resized mesh */
	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "MeshToResize"))
	TObjectPtr<UDataflowMesh> ResizedMesh;

	/** Whether or not to interpolate the normals as well as the positions*/
	UPROPERTY(EditAnywhere, Category = "RBF Resize")
	bool bInterpolateNormals = true;

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface
};