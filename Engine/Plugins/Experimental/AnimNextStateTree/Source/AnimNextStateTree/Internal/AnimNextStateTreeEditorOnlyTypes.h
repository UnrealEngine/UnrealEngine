// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UAnimNextDataInterface_EditorData;
class URigVMGraph;

struct FRigVMCompileSettings;
struct FRigVMClient;

/**
 * Helper struct to contain info needed to compile RigVM Graphs
 */
struct ANIMNEXTSTATETREE_API FAnimNextStateTreeProgrammaticGraphParams
{
	FAnimNextStateTreeProgrammaticGraphParams(UAnimNextDataInterface_EditorData* InEditorData, const FRigVMCompileSettings& InSettings, FRigVMClient& InRigVMClient, TArray<URigVMGraph*>& InOutGraphs)
		: EditorData(InEditorData)
		, Settings(InSettings)
		, RigVMClient(InRigVMClient)
		, OutGraphs(InOutGraphs)
	{
	}

	UAnimNextDataInterface_EditorData* EditorData;
	const FRigVMCompileSettings& Settings;
	FRigVMClient& RigVMClient;
	TArray<URigVMGraph*>& OutGraphs;
};
