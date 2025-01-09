// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "Variables/AnimNextProgrammaticVariable.h"

class UAnimNextDataInterface_EditorData;
class URigVMGraph;

struct FRigVMCompileSettings;
struct FRigVMClient;

/**
 * Helper struct to contain info needed to compile RigVM Variables
 */
struct ANIMNEXTSTATETREE_API FAnimNextStateTreeProgrammaticVariableParams
{
	FAnimNextStateTreeProgrammaticVariableParams(UAnimNextDataInterface_EditorData* InEditorData, const FRigVMCompileSettings& InSettings, FRigVMClient& InRigVMClient, TArray<FAnimNextProgrammaticVariable>& InOutVariables)
		: EditorData(InEditorData)
		, Settings(InSettings)
		, RigVMClient(InRigVMClient)
		, OutVariables(InOutVariables)
	{
	}

	UAnimNextDataInterface_EditorData* EditorData;
	const FRigVMCompileSettings& Settings;
	FRigVMClient& RigVMClient;
	TArray<FAnimNextProgrammaticVariable>& OutVariables;
};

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

#endif // WITH_EDITOR