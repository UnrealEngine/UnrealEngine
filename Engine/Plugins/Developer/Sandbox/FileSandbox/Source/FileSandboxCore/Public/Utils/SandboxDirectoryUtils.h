// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/FunctionFwd.h"

#define UE_API FILESANDBOXCORE_API

class FText;
struct FFileSandboxCore_VersionInfo;

struct FFileSandboxCore_SandboxMetaData;

namespace UE::FileSandboxCore
{
enum class EBreakBehavior : uint8;
using FProcessSandboxDirectorySignature = EBreakBehavior(const FString& InBaseDirectory);


	
/** @return The base directory into which new sandboxes are stored. */
UE_API FString GetBaseSandboxDirectory();

/**
 * Enumerates all directories that contain a sandbox. The search only considers the top-level directories.
 * @param InProcessSandbox Invokes for each found sandbox.
 * @param InBaseDirectory Base directory search for. Either absolute or relative to the process BaseDir().
 */
UE_API void ForEachSandbox(
	TFunctionRef<FProcessSandboxDirectorySignature> InProcessSandbox,
	const FString& InBaseDirectory = GetBaseSandboxDirectory()
	);

/** @return Whether this is a path to the root of a sandbox, i.e. whether it contains the manifest and the metadata file. */
UE_API bool IsRootSandboxDirectory(const FString& InRootDirectory);


/**
 * Writes new metadata for a sandbox.
 * 
 * You're allowed to change the sandbox name. The name of the base directory will remain be changed as well (for consistency).
 * As such, this function will fail if you're trying to rename the sandbox while it is active (for safety & easier implementation reasons).
 * 
 * @param NewMetaData The new metadata to set for the sandbox.
 * @param InSandboxDirectory Path to the base directory of the sandbox, e.g. what's returned by ForEachSandbox. Either absolute or relative to the process BaseDir().
 */
UE_API bool SaveMetaData(
	const FFileSandboxCore_SandboxMetaData& NewMetaData, const FString& InSandboxDirectory
	);
	
/**
 * Reads metadata about a sandbox.
 * @param InSandboxDirectory Path to the base directory of the sandbox, e.g. what's returned by ForEachSandbox. Either absolute or relative to the process BaseDir().
 */
UE_API TOptional<FFileSandboxCore_SandboxMetaData> LoadMetaData(const FString& InSandboxDirectory);


/** @return When the given sandbox was last modified. Returns FDateTime::MinValue() on failure. */
UE_API FDateTime GetLastModified(const FString& InSandboxDirectory);

/** @return Version info for the sandbox saved in this directory. This loads the data from the manifest file. IsInitialized returns false if this fails. */
UE_API FFileSandboxCore_VersionInfo LoadVersionInfo(const FString& InSandboxDirectory);

	
/**
 * Searches for sandboxes with the given name. The search only considers the top-level directories.
 * 
 * @param InSandboxName The name of the sandbox
 * @param InBaseDirectory Base directory search for. Either absolute or relative to the process BaseDir().
 * @return The path to the directory containing the sandbox with the specified name.
 */
UE_API TOptional<FString> FindSandboxByName(
	const FString& InSandboxName,
	const FString& InBaseDirectory = GetBaseSandboxDirectory()
	);


	
enum class EDirectorySuitability : uint8
{
	Suitable,
	EmptyName,
	DuplicateName,
	InvalidPath,
	DirectoryAlreadyExists
};
	
/** @return Whether a sandbox directory named InSandboxName can be put into the InBaseDirectory. */
UE_API EDirectorySuitability DetermineDirectorySuitability(
	const FString& InSandboxName,
	const FString& InBaseDirectory = GetBaseSandboxDirectory(),
	FText* OutReason = nullptr
	);

/** @return EDirectorySuitability explained as reason to the user. */
UE_API FText FormatDirectorySuitabilityAsReason(
	EDirectorySuitability Suitability,
	const FString& InSandboxName,
	const FString& InBaseDirectory = GetBaseSandboxDirectory()
	);
}

#undef UE_API