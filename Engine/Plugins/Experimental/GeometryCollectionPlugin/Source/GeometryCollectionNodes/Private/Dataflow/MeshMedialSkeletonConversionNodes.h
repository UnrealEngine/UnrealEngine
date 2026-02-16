// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "CoreMinimal.h"
#include "Dataflow/DataflowDebugDraw.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/GeometryCollectionSamplingNodes.h"
#include "GeometryCollection/ManagedArrayCollection.h"


#include "MeshMedialSkeletonConversionNodes.generated.h"

UENUM()
enum class EDataflowMedialSkeletonConversionEdgeWeightMethod : uint8
{
	// Favor adding shorter edges first. (Note: Typically not desirable for an animation skeleton.)
	EdgeLength,
	// Favor edges between clusters that are earlier in the medial skeleton array. Because medial spheres are added incrementally in the highest error locations, their order can approximate importance.
	ArrayOrder,
	// Favor adding edges between larger medial spheres first
	AvgRadius
};

UENUM()
enum class EDataflowMedialSkeletonConversionMergeDisconnectedMethod : uint8
{
	// For disconnected components, connect the closest pair of nodes in each disconnected component and the root component
	ConnectClosestBones,
	// Add a top-level root node, and connect the selected root and all disconnected components to this node
	AddTopLevelRoot
};


USTRUCT(meta = (DataflowGeometryCollection))
struct FSkinMeshViaMedialSkeleton : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FSkinMeshViaMedialSkeleton, "SkinMeshViaMedialSkeleton", "MedialSkeletonSampling", "Skeletal Mesh Conversion")

private:
	/** Mesh to add an animation skeleton to */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowIntrinsic, DataflowPassthrough = "Mesh"))
	TObjectPtr<UDynamicMesh> Mesh;

	/** Medial skeleton of input mesh */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic))
	FDataflowMedialSkeleton MedialSkeleton;

	UPROPERTY(EditAnywhere, Category = "Options")
	EDataflowMedialSkeletonConversionEdgeWeightMethod EdgeWeightMethod = EDataflowMedialSkeletonConversionEdgeWeightMethod::ArrayOrder;

	UPROPERTY(EditAnywhere, Category = "Options")
	EDataflowMedialSkeletonConversionMergeDisconnectedMethod MergeDisconnectedMethod = EDataflowMedialSkeletonConversionMergeDisconnectedMethod::ConnectClosestBones;

	/** If non-negative, the index of the medial axis cluster (sphere) to use as the root of the Skeleton */
	UPROPERTY(EditAnywhere, Category = "Options", meta = (DataflowInput))
	int32 RootClusterIndex = INDEX_NONE;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;


public:
	FSkinMeshViaMedialSkeleton(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());
};


namespace UE::Dataflow
{
	void RegisterMeshMedialSkeletonConversionNodes();
}



