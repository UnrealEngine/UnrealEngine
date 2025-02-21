// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "MeshConstraintNodes.generated.h"

class UDataflowMesh;
class UMaterialInterface;


USTRUCT(Meta = (MeshResizing, Experimental))
struct FMeshConstrainedDeformationNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMeshConstrainedDeformationNode, "MeshConstrainedDeformation", "MeshResizing", "Mesh Constrained Deformation")
	DATAFLOW_NODE_RENDER_TYPE("SurfaceRender", FName("UDataflowMesh"), "ResizingMesh")

public:

	FMeshConstrainedDeformationNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "ResizingMesh"))
	TObjectPtr<UDataflowMesh> ResizingMesh;

	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UDataflowMesh> BaseMesh;

	UPROPERTY(EditAnywhere, Category = "Constrained Deformation|Solver", meta = (Min = 0, UIMax = 100))
	int32 Iterations = 100;

	/** Remove shear deformation */
	UPROPERTY(EditAnywhere, Category = "Constrained Deformation|Shear Constraint")
	bool bEnableShearConstraint = true;

	UPROPERTY(EditAnywhere, Category = "Constrained Deformation|Shear Constraint", meta = (Min = 0, Max = 1, EditCondition = "bEnableShearConstraint"))
	float ShearConstraintStrength = 1.f;

	UPROPERTY(meta = (DataflowInput))
	TArray<float> ShearConstraintWeights;

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface
};

namespace UE::MeshResizing
{
	void RegisterMeshConstraintDataflowNodes();
}