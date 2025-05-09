// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "MeshResizing/RBFInterpolation.h"
#include "ApplyResizingNode.generated.h"

class USkeletalMesh;

/** Apply resizing for a given Target Mesh.*/
USTRUCT(Meta = (DataflowCloth, Experimental))
struct FChaosClothAssetApplyResizingNode final : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetApplyResizingNode, "ApplyResizing", "Cloth", "Apply Cloth Outfit Resizing")

public:

	FChaosClothAssetApplyResizingNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface

	UPROPERTY(Meta = (Dataflowinput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** The target mesh that corresponds with the SourceMesh used to generate the InterpolationData. Must have matching vertices with SourceMesh */
	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<const USkeletalMesh> TargetSkeletalMesh;

	/** Source and Target mesh LOD.*/
	UPROPERTY(EditAnywhere, Category = "Resizing", meta = (DataflowInput, ClampMin = 0))
	int32 SkeletalMeshLODIndex = 0;

	/** The pre-calculated base RBF interpolation data.*/
	UPROPERTY(meta = (DataflowInput))
	FMeshResizingRBFInterpolationData InterpolationData;

	/** Force apply to the render mesh. Otherwise, the sim mesh will be resized if it exists, only resizing the render mesh if no sim mesh data exists. */
	UPROPERTY(EditAnywhere, Category = "Resizing", meta = (DataflowInput))
	bool bForceApplyToRenderMesh = false;

	/** The source mesh. Used for CustomResizingRegions. Must have matching vertices with TargetMesh */
	UPROPERTY(meta = (DataflowInput))
	TObjectPtr<const USkeletalMesh> SourceSkeletalMesh;

	/** Skip applying Custom Region Resizing data. */
	UPROPERTY(EditAnywhere, Category = "Resizing", meta = (DataflowInput))
	bool bSkipCustomRegionResizing = false;
};