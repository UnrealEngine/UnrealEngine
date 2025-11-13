// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/FunctionFwd.h"

#define UE_API FILESANDBOXCORE_API

class FText;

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


	
enum class EMetaDataWriteFlags : uint8
{
	None,

	Name = 1 << 0,
	Description = 1 << 1,
	Tags = 1 << 2,
	CustomData = 1 << 3,

	All = Name | Description | Tags | CustomData
};
ENUM_CLASS_FLAGS(EMetaDataWriteFlags);
	
/**
 * Writes new metadata for a sandbox.
 * 
 * You're allowed to change the sandbox name. The name of the base directory will remain be changed as well (for consistency).
 * As such, this function will fail if you're trying to rename the sandbox while it is active (for safety & easier implementation reasons).
 * 
 * @param NewMetaData The new metadata to set for the sandbox.
 * @param InSandboxDirectory Path to the base directory of the sandbox, e.g. what's returned by ForEachSandbox. Either absolute or relative to the process BaseDir().
 * @param InWriteFlags Optional. A property mask of properties you want to write. If you only wanted to write the Description, you can leave the other members blank.
 */
UE_API bool SaveMetaData(
	const FFileSandboxCore_SandboxMetaData& NewMetaData, const FString& InSandboxDirectory, 
	EMetaDataWriteFlags InWriteFlags = EMetaDataWriteFlags::All
	);
	
/**
 * Reads metadata about a sandbox.
 * @param InSandboxDirectory Path to the base directory of the sandbox, e.g. what's returned by ForEachSandbox. Either absolute or relative to the process BaseDir().
 */
UE_API TOptional<FFileSandboxCore_SandboxMetaData> LoadMetaData(const FString& InSandboxDirectory);

	
	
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