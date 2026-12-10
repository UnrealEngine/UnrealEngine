// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowSkeleton.h"
#include "Engine/SkeletalMesh.h"

#include "MergeMeshesUsingSkeletonDataflowNode.generated.h"

/**
 * Builds one skeletal mesh from two source meshes and a combined skeleton, for example the output
 * of CombineSkeletons. The result uses the combined skeleton exactly. Skin weights from both meshes
 * are kept: a source bone that is missing from the combined skeleton hands its vertices to its
 * nearest parent bone that is present.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FMergeMeshesUsingSkeletonDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMergeMeshesUsingSkeletonDataflowNode,
		"MergeMeshesUsingSkeleton",
		"Skeleton",
		"Merge Meshes Skeleton Skeletal Bake Combine Skin Weights")

private:
	/** The combined skeleton, for example from CombineSkeletons. Its bone names, parents and positions are used as-is. */
	UPROPERTY(meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Merged Skeleton"))
	FDataflowSkeleton MergedSkeleton;

	/** The first source mesh, usually the body. A disabled node passes it through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeletal Mesh A"))
	TObjectPtr<const USkeletalMesh> SkeletalMeshA = nullptr;

	/** The second source mesh, usually the legs. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeletal Mesh B"))
	TObjectPtr<const USkeletalMesh> SkeletalMeshB = nullptr;

	/** Text that was added to the front of Skeletal Mesh A's bone names when the skeleton was combined. Usually empty. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString BonePrefixA = TEXT("");

	/** Text that was added to the front of Skeletal Mesh B's bone names when the skeleton was combined. Must match the combine node. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString BonePrefixB = TEXT("leg_");

	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "SkeletalMeshA", DisplayName = "Merged Mesh"))
	TObjectPtr<const USkeletalMesh> MergedMesh = nullptr;

public:
	FMergeMeshesUsingSkeletonDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
