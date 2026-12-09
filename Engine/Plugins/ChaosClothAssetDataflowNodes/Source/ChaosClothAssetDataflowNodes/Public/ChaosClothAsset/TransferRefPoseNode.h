// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "TransferRefPoseNode.generated.h"

class USkeletalMesh;

/**
 * Transfers a cloth collection's reference pose to another Skeletal Mesh's reference pose.
 */
USTRUCT(Meta = (Experimental, DataflowCloth))
struct FChaosClothAssetTransferRefPoseNode final : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FChaosClothAssetTransferRefPoseNode, "TransferRefPose", "Cloth", "Cloth Transfer Reference Pose Skeleton")

public:
	FChaosClothAssetTransferRefPoseNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	//~ Begin FDataflowNode interface
	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
	//~ End FDataflowNode interface

	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Collection"))
	FManagedArrayCollection Collection;

	/** The Skeletal Mesh to transfer to. Only its reference skeleton is read. */
	UPROPERTY(EditAnywhere, Category = "Transfer Ref Pose", Meta = (DataflowInput))
	TObjectPtr<const USkeletalMesh> SkeletalMesh;
};
