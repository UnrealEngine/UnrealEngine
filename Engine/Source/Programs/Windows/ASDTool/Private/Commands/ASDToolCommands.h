// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ASDUtils.h"   // ASDCore::FApplicationDesc

// ASDTool - Advanced Shader Delivery Tool. See ASDTool.cpp for the user-facing usage.

DECLARE_LOG_CATEGORY_EXTERN(LogASDTool, Log, All);

namespace ASDTool
{

// Subcommand entry points. See each .cpp for argument parsing and behavior.
int32 GenerateSODBs(const ASDCore::FApplicationDesc& AppDesc);
int32 SetupCompileJobs(const ASDCore::FApplicationDesc& AppDesc);
int32 CompilePSDBs(const ASDCore::FApplicationDesc& AppDesc);  // Dispatcher: spawn N workers, merge shards, compress.
int32 CompileWorker();       // Spawned-child compile loop (file or shared input). Not user-facing.
int32 CompilePSO(const ASDCore::FApplicationDesc& AppDesc);    // Single-PSO debug repro tool (in-process).
int32 RegisterPSDBs(const ASDCore::FApplicationDesc& AppDesc);
int32 DownloadPSDBs();   // Detect local adapter, download matching PSDB from a staged build
int32 DownloadManifest(); // Download and validate a public PSDB manifest
int32 UploadPSDBs();     // Upload manifest and PSDB files to S3

/** compilepsdbs: BPT needs an explicit -ManifestPath=, not the one derived from the job outputs. */
bool ValidateBptManifestPathArg(bool bBptDelivery, bool bHasManifestPathArg, FString& OutError);

} // namespace ASDTool
