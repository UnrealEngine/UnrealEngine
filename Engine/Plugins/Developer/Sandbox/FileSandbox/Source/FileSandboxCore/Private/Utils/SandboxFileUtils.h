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

/* @return The name to give the manifest file. */
FString GetManifestFileName();
/* @return The name to give the metadata file. */
FString GetMetadataFileName();

/** @return Path to directory in the sandbox file structure where mount points are stored, i.e. "MySandbox/Sandbox" */
FString GetSandboxMountPointRoot(const FString& InSandboxRootPath);
}