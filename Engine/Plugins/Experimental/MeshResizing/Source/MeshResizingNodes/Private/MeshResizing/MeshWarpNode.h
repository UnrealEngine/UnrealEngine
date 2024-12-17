// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "MeshWarpNode.generated.h"

class UDynamicMesh;
class UMaterialInterface;

USTRUCT(Meta = (MeshResizing, Experimental))
struct FMeshWarpNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMeshWarpNode, "MeshWarp", "MeshResizing", "Mesh Warp")
	DATAFLOW_NODE_RENDER_TYPE_START()
	DATAFLOW_NODE_RENDER_TYPE_ADD("SurfaceRender", FName("FDynamicMesh3"), "BlendedTargetMesh")
	DATAFLOW_NODE_RENDER_TYPE_ADD("SurfaceRender", FName("FDynamicMesh3"), { "ResizedMesh", "MaterialArray" })
	DATAFLOW_NODE_RENDER_TYPE_END()

public:

	FMeshWarpNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:

	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UDynamicMesh> MeshToResize;

	UPROPERTY(meta = (DataflowInput))
	TArray<TObjectPtr<UMaterialInterface>> MeshToResizeMaterialArray;

	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UDynamicMesh> SourceMesh;

	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<UDynamicMesh> TargetMesh;


	UPROPERTY(meta = (DataflowOutput))
	TObjectPtr<UDynamicMesh> BlendedTargetMesh;

	UPROPERTY(meta = (DataflowOutput))
	TObjectPtr<UDynamicMesh> ResizedMesh;

	UPROPERTY(meta = (DataflowOutput))
	TArray<TObjectPtr<UMaterialInterface>> MaterialArray;


	UPROPERTY(EditAnywhere, Category = "Warp", meta = (Min = 0.0f, UIMin = 0.0f, Max = 1.0f, UIMax = 1.0f))
	float Alpha;

	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface
};
