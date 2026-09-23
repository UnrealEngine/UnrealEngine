// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ASDUtils.h"   // ASDCore::FApplicationDesc
#include "ASDCompileJobList.h"
#include "CompileDiscovery.h"
#include "CompileProfile.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Parameters for building a compile job list. BuildCompileJobList discovers IHV plugins +
// adapters, applies the compile profile, and forms the (plugin x family x ABI x SODB) job
// set in memory -- no job-list JSON file required.
//--------------------------------------------------------------------------------------------------
struct FBuildCompileJobListParams
{
	FString SODBPath;             // SODB file or directory of .sodb files (required)
	FString OutputDir;            // Root for per-job OutputPath (required)
	FString PluginDir;            // IHV compiler plugin DLL root (required)

	// Application identity stamped into every job (parsed once via ParseAppIdentity in ASDTool.cpp).
	ASDCore::FApplicationDesc AppDesc;

	FString AdapterFamily;        // Single-family override (bypasses the profile); empty = all
	uint64  ABI = 0;              // ABI to pair with AdapterFamily (0 = all reported)

	FString CompileProfileFile;   // Optional compile-profile JSON path
	FString ProfileName;          // Profile to select within the file
	bool    bLocalAdapter = false;// Restrict to installed-GPU families
};

//--------------------------------------------------------------------------------------------------
// BuildCompileJobList  -- Discover plugins/adapters, apply the profile, and produce the job list
// in memory. Returns false (with OutError set) on any fatal setup error. Logs progress.
//
// Independent of the compile pipeline: clean (FBuildCompileJobListParams) -> (FASDCompileJobList) transform,
// usable by any host that wants to form a job set (CompilePSDBs uses it for its Setup overload).
//--------------------------------------------------------------------------------------------------
bool BuildCompileJobList(
	const FBuildCompileJobListParams& Params,
	ASDCore::FASDCompileJobList& OutJobList,
	FString& OutError);

bool ApplyCompileProfile(
	const FASDCompileProfile& Profile,
	const TArray<FCompilerPlugin>& Plugins,
	TArray<ASDCore::FASDCompileJobItem>& Jobs,
	FString& OutError);

bool DeduplicateCompileJobs(
	TArray<ASDCore::FASDCompileJobItem>& Jobs,
	FString& OutError);

} // namespace ASDTool
