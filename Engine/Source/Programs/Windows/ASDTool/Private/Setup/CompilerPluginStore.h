// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "CompileDiscovery.h"

namespace ASDTool
{

/** Load <PluginDir>/ASDCompilerPlugins.json (schema 2) into one FCompilerPlugin per stored version.
 *  Only versions[] and their eligible families[] are read: observed[] versions have no files on disk
 *  and enumeratedFamilies[] is the listing before policy overrides. Fails on a missing file, schema
 *  mismatch, unsafe path, malformed field, duplicate IHV/version or family, or missing entry-point DLL. */
bool LoadCompilerPluginStore(const FString& PluginDir, TArray<FCompilerPlugin>& OutPlugins, FString& OutError);

/** Read a preview plugin folder: the vendor descriptor D3D12StateObjectCompilerPlugin.json names the
 *  IHV ('vendor') and the entry-point DLL ('plugin', relative to the folder) of its windows/x64
 *  implementation; the folder name is the compiler version. Adapter families are not filled in. */
bool ReadPreviewCompilerPlugin(const FString& PluginFolder, FCompilerPlugin& OutPlugin, FString& OutError);

/** Check a plugin's adapter families: each name must be usable as an output folder and appear
 *  once, and each family must list at least one ABI. Applied to store and preview plugins alike. */
bool ValidateAdapterFamilies(const FCompilerPlugin& Plugin, FString& OutError);

/** Plugin with the given IHV and compiler version, or nullptr. */
const FCompilerPlugin* FindCompilerPlugin(const TArray<FCompilerPlugin>& Plugins, const FString& IHVName, const FString& CompilerVersion);

} // namespace ASDTool
