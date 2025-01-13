// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "ClothCollectionToDynamicMeshNode.generated.h"


class UDynamicMesh;
class UMaterialInterface;

/** Convert a Cloth Collection mesh to a dynamic mesh.
 */
USTRUCT(Meta = (DataflowCloth, Experimental))
struct FChaosClothAssetCollectionToDynamicMeshNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetCollectionToDynamicMeshNode, "ClothCollectionToDynamicMesh", "Cloth", "Cloth Collection Dynamic Mesh")
	DATAFLOW_NODE_RENDER_TYPE_START()
	DATAFLOW_NODE_RENDER_TYPE_ADD("SurfaceRender", FName("FDynamicMesh3"), {"SimDynamicMesh"})
	DATAFLOW_NODE_RENDER_TYPE_ADD("SurfaceRender", FName("FDynamicMesh3"), {"RenderDynamicMesh", "RenderMaterials"})
	DATAFLOW_NODE_RENDER_TYPE_END()

public:

	FChaosClothAssetCollectionToDynamicMeshNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

private:

	UPROPERTY(Meta = (DataflowInput))
	FManagedArrayCollection Collection;

	/** Output sim collection dynamic mesh. */
	UPROPERTY(meta = (DataflowOutput))
	TObjectPtr<UDynamicMesh> SimDynamicMesh;

	/** Output render collection dynamic mesh. */
	UPROPERTY(meta = (DataflowOutput))
	TObjectPtr<UDynamicMesh> RenderDynamicMesh;

	/** Render materials.*/
	UPROPERTY(meta = (DataflowOutput))
	TArray<TObjectPtr<UMaterialInterface>> RenderMaterials;

};


/** Update cloth collection attributes from a DynamicMesh
 */
USTRUCT(Meta = (DataflowCloth, Experimental))
struct FChaosClothAssetUpdateClothFromDynamicMeshNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetUpdateClothFromDynamicMeshNode, "UpdateClothFromDynamicMesh", "Cloth", "Update Cloth Collection Dynamic Mesh Cloth")
	DATAFLOW_NODE_RENDER_TYPE("SurfaceRender", FName("FClothCollection"), "Collection")

public:

	FChaosClothAssetUpdateClothFromDynamicMeshNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

private:

	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	UPROPERTY(Meta = (DataflowInput))
	TObjectPtr<UDynamicMesh> DynamicMesh;

	/** Copy DynamicMesh Vertex Positions to Render Positions */
	UPROPERTY(EditAnywhere, Category = "DynamicMesh To Cloth Collection")
	bool bCopyToRenderPositions = false;

	/** Copy DynamicMesh Vertex Positions to Sim3D Positions */
	UPROPERTY(EditAnywhere, Category = "DynamicMesh To Cloth Collection")
	bool bCopyToSim3DPositions = false;

	/** Copy DynamicMesh UVs to Sim2D Positions */
	UPROPERTY(EditAnywhere, Category = "DynamicMesh To Cloth Collection")
	bool bCopyUVsToSim2DPositions = false;

	/** Which UV Channel to use at Sim2D Positions */
	UPROPERTY(EditAnywhere, Category = "DynamicMesh To Cloth Collection", meta = (EditCondition = "bCopyUVsToSim2DPositions", EditConditionHides))
	int32 UVChannelIndex = 0;
};
