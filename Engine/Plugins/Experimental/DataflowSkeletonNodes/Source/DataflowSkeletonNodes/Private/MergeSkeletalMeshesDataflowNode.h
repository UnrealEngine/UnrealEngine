// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Engine/SkeletalMesh.h"

#include "MergeSkeletalMeshesDataflowNode.generated.h"

/**
 * Merges two skeletal meshes into one. Skin weights from both are kept. Bones with the same name
 * become one bone; all other bones from both meshes are kept.
 *
 * To also add bones where the two meshes touch, use AttachBonesAtMeshIntersections.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FMergeSkeletalMeshesDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMergeSkeletalMeshesDataflowNode,
		"MergeSkeletalMeshes",
		"Skeleton",
		"Merge Skeletal Meshes Combine Append Skin Weights")

private:
	/** The first mesh. A disabled node passes it through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Base Mesh"))
	TObjectPtr<const USkeletalMesh> BaseMesh = nullptr;

	/** The mesh to merge into the Base Mesh. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Attach Mesh"))
	TObjectPtr<const USkeletalMesh> AttachMesh = nullptr;

	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "BaseMesh", DisplayName = "Merged Mesh"))
	TObjectPtr<const USkeletalMesh> MergedMesh = nullptr;

public:
	FMergeSkeletalMeshesDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
