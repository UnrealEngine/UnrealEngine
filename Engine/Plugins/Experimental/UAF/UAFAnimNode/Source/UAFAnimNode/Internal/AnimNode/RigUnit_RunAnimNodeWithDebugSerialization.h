// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNode/RigUnit_RunAnimNode_v2.h"
#include "Containers/UnrealString.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeSerialization.h"

#include "RigUnit_RunAnimNodeWithDebugSerialization.generated.h"

#define UE_API UAFANIMNODE_API

/**
 * Runs an anim node, and captures or restores the state of the tree it runs in the same update.
 *
 * It reaches the tree through the work data it owns, which lets a restore land before the update: the tree
 * goes back to the captured state and then advances from it, the order a rollback needs. A restore rebuilds
 * the tree from the snapshot alone, and leaves the running tree untouched unless the whole clone succeeds.
 *
 * Asking for both in one update restores first, so the capture writes the state the restored tree reached
 * by the end of the update.
 *
 * Rewind debugger tracks follow this unit because the update it runs traces under Run Anim Node's struct type.
 */
USTRUCT(meta=(DisplayName="Run Anim Node With Debug Serialization", Category="Anim Node", NodeColor="0, 1, 1", Keywords="Animation, Node, Graph, AnimNode, Serialize, Deserialize, Save, Load, Snapshot, Capture, Restore, State, Rollback"))
struct FRigUnit_RunAnimNodeWithDebugSerialization : public FRigUnit_RunAnimNode_v2
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	// Captures the whole tree every update while set
	UPROPERTY(EditAnywhere, Category = "Serialize", meta = (Input))
	bool bCapture = false;

	// Also writes each capture to FilePath. The file only restores in the build that wrote it.
	UPROPERTY(EditAnywhere, Category = "Serialize", meta = (Input))
	bool bSaveToFile = false;

	// Restores before every update while set, so leaving it on replays the same update forever
	UPROPERTY(EditAnywhere, Category = "Deserialize", meta = (Input))
	bool bRestore = false;

	// Restores from FilePath instead of the Snapshot pin, at the cost of synchronous IO on the update thread
	UPROPERTY(EditAnywhere, Category = "Deserialize", meta = (Input))
	bool bLoadFromFile = false;

	// What a capture writes and a restore reads. Emptied when a requested capture fails, so a restore wired
	// to it restores nothing rather than something stale.
	UPROPERTY(EditAnywhere, Category = "Snapshot", meta = (Input, Output))
	FUAFAnimNodeStateSnapshot Snapshot;

	// Where bSaveToFile writes and bLoadFromFile reads. A relative path resolves against the project's
	// Saved directory.
	UPROPERTY(EditAnywhere, Category = "Snapshot", meta = (Input))
	FString FilePath;

	// Whether the requested capture and restore happened; true when neither was requested. The anim node
	// updates either way.
	UPROPERTY(EditAnywhere, Category = "Snapshot", meta = (Output))
	bool bSuccess = false;

	// Temporary: the descs read back by the last successful restore. Held for as long as the tree cloned
	// alongside them runs, so that tree can point into them.
	UPROPERTY(transient)
	TArray<TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>> RestoredDescs;
};

#undef UE_API
