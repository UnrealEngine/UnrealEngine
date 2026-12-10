// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowCore.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSkeleton.h"

#include "RemoveCollinearBonesDataflowNode.generated.h"

/**
 * Simplifies a skeleton by removing bones that sit on a straight run between their parent and
 * their child. A bone is removed when the chain bends by less than Angle Threshold at that bone.
 * The root, end bones, bones where the chain splits, and bones at real bends (elbows, knees) are
 * always kept. Children of a removed bone attach to the closest kept bone above them.
 */
USTRUCT(meta = (Experimental, DataflowGeometryCollection))
struct FRemoveCollinearBonesDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FRemoveCollinearBonesDataflowNode,
		"RemoveCollinearBones",
		"Skeleton",
		"Remove Collinear Bones Simplify Prune Cleanup Skeleton")

private:
	/** The skeleton to simplify. A disabled node passes it through unchanged. */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Skeleton", DataflowIntrinsic))
	FDataflowSkeleton Skeleton;

	/**
	 * How much the chain must bend at a bone, in degrees, for the bone to be kept. Bones on
	 * straighter runs are removed. Start around 10 and raise it if extra bones remain.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameters",
		meta = (DataflowInput, ClampMin = "0.0", ClampMax = "90.0", UIMin = "0.0", UIMax = "90.0"))
	float AngleThresholdDegrees = 10.f;

public:
	FRemoveCollinearBonesDataflowNode(const UE::Dataflow::FNodeParameters& InParam,
		FGuid InGuid = FGuid::NewGuid());

private:
	virtual void Evaluate(UE::Dataflow::FContext& Context,
		const FDataflowOutput* Out) const override;
};
