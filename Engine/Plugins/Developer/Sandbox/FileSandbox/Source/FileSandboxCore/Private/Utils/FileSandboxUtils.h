// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FString;
struct FFileSandboxCore_ManifestData;
template<typename OptionalType> struct TOptional;

namespace UE::FileSandboxCore
{
/** Saves the manifest file. */
bool SaveManifest(const FFileSandboxCore_ManifestData& InData, const FString& InRootDirectory);
/** Loads the manifest file. */
TOptional<FFileSandboxCore_ManifestData> LoadManifest(const FString& InRootDirectory, bool bLogErrorIfNotExist = true);

/** @return Whether this is a path to the root of a sandbox, i.e. whether it contains the manifest and the metadata file. */
bool IsRootSandboxDirectory(const FString& InRootDirectory);

/* @return The name to give the manifest file. */
FString GetManifestFileName();
/* @return The name to give the metadata file. */
FString GetMetadataFileName();
}