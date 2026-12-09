// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/RigUnit_AnimNextBase.h"

#include "RigUnit_UAFGetTotalWeight.generated.h"

#define UE_API UAFANIMNODE_API

/**
 * Reads the total weight of the updating UAF node.
 * The total weight is the weight the node reaches the graph output with.
 * It multiplies the node's own blend weight with the blend weight of every ancestor.
 * An ancestor can replace that product with an absolute weight.
 * Outside a node update, Total Weight is 0 and Valid is false.
 */
USTRUCT(meta=(DisplayName="Get Total Weight (Only Valid During Node Update)", Category="Anim Node", NodeColor="0, 1, 1", Varying,
	Keywords="Weight,Blend,Alpha,Relevance,Total"))
struct FRigUnit_UAFGetTotalWeight : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	/** Total weight of the updating node, or 0 outside a node update. */
	UPROPERTY(EditAnywhere, DisplayName = "Total Weight", Category = "Blend", meta = (Output))
	float TotalWeight = 0.0f;

	/** Whether an anim node update is running. */
	UPROPERTY(EditAnywhere, DisplayName = "Valid", Category = "Blend", meta = (Output))
	bool bValid = false;
};

#undef UE_API
