// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "ASDCompileCoordinatorCommandlet.generated.h"

/**
 * Coordinates distributed PSDB compilation.
 *
 * Reads a job list JSON (produced by `ASDTool setupcompilejobs`) and dispatches each entry
 * through IDistributedBuildController (UBA). The compiled .psdb is transported back to
 * FASDCompileJobItem::OutputPath via FTaskCommandData::AdditionalOutputFolders (the file is
 * materialized on the dispatcher by UBA's filesystem detours, not its SCW main-output path).
 *
 * Usage:
 *   UnrealEditor-Cmd.exe <Project> -run=ASDCompileCoordinator -JobListFile=<path> [options]
 *
 * See Main() for the full option list, including -UseCompilerExe / -UseCompilerExeDirect
 * debug flags.
 */
UCLASS()
class UASDCompileCoordinatorCommandlet : public UCommandlet
{
	GENERATED_UCLASS_BODY()

	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface
};
