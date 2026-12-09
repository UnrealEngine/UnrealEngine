// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/RigUnit_AnimNextBase.h"

#include "RigUnit_UAFGetIsBlendingOut.generated.h"

#define UE_API UAFANIMNODE_API

/**
 * Reads whether the updating UAF node blends out.
 * A transition marks its outgoing pose as blending out.
 * A layer marks itself as blending out while it fades out.
 * The flag covers every node below the marked node.
 * Outside a node update, Is Blending Out and Valid are false.
 */
USTRUCT(meta=(DisplayName="Get Is Blending Out (Only Valid During Node Update)", Category="Anim Node", NodeColor="0, 1, 1", Varying,
	Keywords="Blend,Blending,Out,BlendOut,Transition,Fade"))
struct FRigUnit_UAFGetIsBlendingOut : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	/** Whether the updating node blends out, or false outside a node update. */
	UPROPERTY(EditAnywhere, DisplayName = "Is Blending Out", Category = "Blend", meta = (Output))
	bool bIsBlendingOut = false;

	/** Whether an anim node update is running. */
	UPROPERTY(EditAnywhere, DisplayName = "Valid", Category = "Blend", meta = (Output))
	bool bValid = false;
};

#undef UE_API
