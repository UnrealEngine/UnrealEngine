// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "IO/IoHash.h"
#include "Modules/BuildVersion.h"

/**
 * Stores a record of a built target, with all metadata that other tools may need to know about the build.
 */
class FModuleManifest
{
public:
	FString BuildId;
	/** Name of the compiler these modules were built with. Empty for manifests written before the field existed. */
	FString Compiler;
	/** Version of the compiler these modules were built with. Empty for manifests written before the field existed. */
	FString CompilerVersion;
	TMap<FString, FString> ModuleNameToFileName;
	TMap<FString, TArray<FString>> LibraryDependencies;
	/** A hash of each listed module's source files, for targets that write them (TargetRules.bWriteModuleSourceHashes, ModuleSourceHashTargets) */
	TMap<FString, FIoHash> ModuleSourceHashes;

	/**
	 * Default constructor 
	 */
	CORE_API FModuleManifest();

	/**
	 * Gets the path to a version manifest for the given folder.
	 *
	 * @param DirectoryName		Directory to read from
	 * @param bIsGameFolder		Whether the directory is a game folder of not. Used to adjust the name if the application is running in DebugGame.
	 * @return The filename of the version manifest.
	 */
	static CORE_API FString GetFileName(const FString& DirectoryName, bool bIsGameFolder);

	/**
	 * Read a version manifest from disk.
	 *
	 * @param FileName		Filename to read from
	 */
	static CORE_API bool TryRead(const FString& FileName, FModuleManifest& Manifest);
};
