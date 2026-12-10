// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Discovery types. Populated from the compiler plugin store manifest, or for preview plugins by
// running D3D12StateObjectCompiler.exe in list-mode; consumed by BuildCompileJobsForFamily and the
// profile filter in CompileJobBuilder.cpp.
//--------------------------------------------------------------------------------------------------

struct FAdapterFamily
{
	FString Name;              // e.g. "AMD_NAVI31:gfx1100"
	TArray<uint64> ABIVersions;
};

struct FCompilerPlugin
{
	FString DllPath;
	FString IHVName;           // e.g. "AMD"
	FString CompilerVersion;   // store 'version' or preview folder name, e.g. "32.0.32015.2008"
	TArray<FAdapterFamily> Families;
	bool    bPrerelease = false; // Store version flagged prerelease; compiled only when a profile pins it
	bool    bPreview = false;    // Given by -PreviewPlugin; the store is not loaded alongside it
};

struct FLocalAdapterInfo
{
	FString FamilyName;
	uint64 MinABIVersion = 0;
	uint64 MaxABIVersion = 0;
};

//--------------------------------------------------------------------------------------------------
// Plugin + adapter discovery. Functions log on LogASDTool, return 0 on success.
//--------------------------------------------------------------------------------------------------

/** Load the compiler plugin store at PluginDir, or, when preview plugin folders are given, only
 *  those folders (PluginDir is then ignored). A preview folder holds the vendor's
 *  D3D12StateObjectCompilerPlugin.json; its adapter families are enumerated with `list --plugin`.
 *  Two previews may not share an IHV/version. Logs a one-line summary. */
int32 DiscoverAndEnumeratePlugins(
	const FString& PluginDir,
	const TArray<FString>& PreviewPluginDirs,
	TArray<FCompilerPlugin>& OutPlugins);

/** Query installed GPUs via `list --adapters` and log the ABI range for each match. */
int32 EnumerateAndLogLocalAdapters(TArray<FLocalAdapterInfo>& OutAdapters);

} // namespace ASDTool
