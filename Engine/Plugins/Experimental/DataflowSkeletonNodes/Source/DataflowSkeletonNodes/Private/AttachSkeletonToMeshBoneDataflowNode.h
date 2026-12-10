// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowSkeleton.h"
#include "Engine/SkeletalMesh.h"

#include "AttachSkeletonToMeshBoneDataflowNode.generated.h"

/**
 * Adds a skeleton to an existing skeletal mesh: the skeleton's root is attached under a bone of the
 * mesh. The mesh's own bones, skin weights and materials are kept. The added bones do not move any
 * vertices yet; they are ready for skinning or animation further down the graph.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FAttachSkeletonToMeshBoneDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FAttachSkeletonToMeshBoneDataflowNode,
		"AttachSkeletonToMeshBone",
		"Skeleton",
		"Attach Skeleton Skeletal Mesh Bone Parent Append")

private:
	/** The skeleton to add to the mesh. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Skeleton To Attach"))
	FDataflowSkeleton SkeletonToAttach;

	/** The skeletal mesh to add the skeleton to. A disabled node passes it through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Existing Mesh"))
	TObjectPtr<const USkeletalMesh> ExistingMesh = nullptr;

	/** Bone in the Existing Mesh to attach the skeleton under. Leave empty to use the mesh's root bone. */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (DataflowInput))
	FString TargetBoneName;

	/**
	 * Text added to the front of every added bone name, for when the skeleton and the mesh use the
	 * same names (for example both have a 'pelvis'). Leave empty to keep the names.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FString AttachedBonePrefix;

	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "ExistingMesh", DisplayName = "Skeletal Mesh"))
	TObjectPtr<const USkeletalMesh> SkeletalMeshOut = nullptr;

public:
	FAttachSkeletonToMeshBoneDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
