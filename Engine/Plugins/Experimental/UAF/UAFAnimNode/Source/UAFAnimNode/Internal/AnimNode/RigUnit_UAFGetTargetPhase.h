// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/RigUnit_AnimNextBase.h"

#include "RigUnit_UAFGetTargetPhase.generated.h"

#define UE_API UAFANIMNODE_API

/**
 * Reads the target phase of the updating UAF node.
 * A syncing parent sets the target phase for its children to match.
 * Get Timeline State reads the node's own phase.
 * Outside a node update, Target Phase is 0, and Has Target Phase and Valid are false.
 */
USTRUCT(meta=(DisplayName="Get Target Phase (Only Valid During Node Update)", Category="Anim Node", NodeColor="0, 1, 1", Varying,
	Keywords="Phase,Sync,Target,Leader,Synchronization"))
struct FRigUnit_UAFGetTargetPhase : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	/** Target phase in cycles, or 0 when no parent drives sync. */
	UPROPERTY(EditAnywhere, DisplayName = "Target Phase", Category = "Sync", meta = (Output))
	float TargetPhase = 0.0f;

	/**
	 * Whether a parent drives sync.
	 * Target Phase holds a value only when Has Target Phase is true.
	 */
	UPROPERTY(EditAnywhere, DisplayName = "Has Target Phase", Category = "Sync", meta = (Output))
	bool bHasTargetPhase = false;

	/** Whether an anim node update is running. */
	UPROPERTY(EditAnywhere, DisplayName = "Valid", Category = "Sync", meta = (Output))
	bool bValid = false;
};

#undef UE_API
