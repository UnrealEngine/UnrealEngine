// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"

#define UE_API ANIMNEXTANIMGRAPHUNCOOKEDONLY_API

class URigVMNode;
class UAnimNextController;
class URigVMController;
class UAnimNextRigVMAssetEditorData;
struct FAnimNextAssetRegistryExports;

namespace UE::AnimNext::UncookedOnly
{

struct FAnimGraphUtils
{
	/** Set up a simple animation graph */
	static UE_API void SetupAnimGraph(const FName EntryName, URigVMController* InController, bool bSetupUndoRedo = true, bool bPrintPythonCommand = false);

	/** Check whether the supplied node is a trait stack */
	static UE_API bool IsTraitStackNode(const URigVMNode* InModelNode);

	// Gets the exported manifest nodes that are used by a RigVM asset
	static UE_API void GetAssetManifestNodesRegistryExports(const UAnimNextRigVMAssetEditorData* InEditorData, FAnimNextAssetRegistryExports& OutExports);

	// Gets all the manifest node defs that are exported to the asset registry
	static UE_API bool GetExportedManifestNodesFromAssetRegistry(TMap<FAssetData, FAnimNextAssetRegistryExports>& OutExports);

	// Returns true if the node is exposed to the manifest
	static UE_API bool IsExposedToManifest(const URigVMNode* InModelNode);

	static UE_API bool RequestVMAutoRecompile(UAnimNextRigVMAssetEditorData* EditorData);
};

}

#undef UE_API
