// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/RigUnit_AnimNextBase.h"

#include "RigUnit_UAFGetPlayRate.generated.h"

#define UE_API UAFANIMNODE_API

/**
 * Reads the play rate of the updating UAF node.
 * The play rate is the product of every play rate applied above the node.
 * Play Rate stays correct when the delta time is 0, unlike scaled delta time divided by unscaled delta time.
 * Outside a node update, Play Rate is 1 and Valid is false.
 */
USTRUCT(meta=(DisplayName="Get Play Rate (Only Valid During Node Update)", Category="Anim Node", NodeColor="0, 1, 1", Varying,
	Keywords="Play,Rate,PlayRate,Speed,Scale,Time"))
struct FRigUnit_UAFGetPlayRate : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	/** Play rate of the updating node, or 1 outside a node update. */
	UPROPERTY(EditAnywhere, DisplayName = "Play Rate", Category = "Time", meta = (Output))
	float PlayRate = 1.0f;

	/** Whether an anim node update is running. */
	UPROPERTY(EditAnywhere, DisplayName = "Valid", Category = "Time", meta = (Output))
	bool bValid = false;
};

#undef UE_API
