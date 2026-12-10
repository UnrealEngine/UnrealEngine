// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Engine/SkeletalMesh.h"

#include "MergeUnderCommonRootDataflowNode.generated.h"

/**
 * Merges two skeletal meshes into one, under a new shared root bone (named "pelvis" by default).
 * The new root sits at the center of the Base Mesh's bones, and the top bones of both meshes are
 * attached under it. Skin weights from both meshes are kept.
 *
 * Typical use: join a legs mesh and a tentacles mesh into one creature whose limbs all hang off a
 * single pelvis.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FMergeUnderCommonRootDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMergeUnderCommonRootDataflowNode,
		"MergeUnderCommonRoot",
		"Skeleton",
		"Merge Common Root Pelvis Skeletal Meshes Combine")

private:
	/** The first mesh. The new root is placed at the center of its bones. A disabled node passes it through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Base Mesh"))
	TObjectPtr<const USkeletalMesh> BaseMesh = nullptr;

	/** The mesh to merge into the Base Mesh. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowIntrinsic, DisplayName = "Attach Mesh"))
	TObjectPtr<const USkeletalMesh> AttachMesh = nullptr;

	/** Name of the new shared root bone. Neither mesh may already have a bone with this name. */
	UPROPERTY(EditAnywhere, Category = "Parameters")
	FName RootBoneName = TEXT("pelvis");

	UPROPERTY(meta = (DataflowOutput, DataflowPassthrough = "BaseMesh", DisplayName = "Merged Mesh"))
	TObjectPtr<const USkeletalMesh> MergedMesh = nullptr;

public:
	FMergeUnderCommonRootDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
