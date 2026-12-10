// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Engine/SkeletalMesh.h"

#include "ReRootSkeletalMeshDataflowNode.generated.h"

/**
 * Makes the bone nearest the center of a skeletal mesh's bones the new root. Every parent-child
 * link is kept, but links between the old root and the new root flip direction. No bone moves, and
 * skin weights are kept. Bones that are not connected to the new root become extra roots.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FReRootSkeletalMeshDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FReRootSkeletalMeshDataflowNode,
		"ReRootSkeletalMesh",
		"Skeleton",
		"ReRoot Root Skeletal Mesh Hierarchy Restructure Reparent")

private:
	/** The skeletal mesh to re-root. A disabled node passes it through unchanged. */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "SkeletalMesh", DataflowIntrinsic, DisplayName = "Skeletal Mesh"))
	TObjectPtr<USkeletalMesh> SkeletalMesh = nullptr;

public:
	FReRootSkeletalMeshDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};
