// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/DirectoryTree.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/PackageName/MountPointPrivate.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Templates/UniquePtr.h"

struct FLongPackagePathsSingleton
{
	mutable FTransactionallySafeRWLock MountLock;

	FString ConfigRootPath;
	FString EngineRootPath;
	FString GameRootPath;
	FString ScriptRootPath;
	FString MemoryRootPath;
	FString TempRootPath;

	FString VerseSubPath;

	FString EngineContentPath;
	FString ContentPathShort;
	FString EngineShadersPath;
	FString EngineShadersPathShort;
	FString GameContentPath;
	FString GameConfigPath;
	FString GameScriptPath;
	FString GameSavedPath;
	FString GameContentPathRebased;
	FString GameConfigPathRebased;
	FString GameScriptPathRebased;
	FString GameSavedPathRebased;

	TDirectoryTree<UE::PackageName::FMountPoint*> RootPathTree;
	TDirectoryTree<UE::PackageName::FMountPoint*> ContentPathTree;
	TArray<TUniquePtr<UE::PackageName::FMountPoint>> MountPoints;

	// singleton
	static FLongPackagePathsSingleton& Get();

	/** Initialization function to setup content paths that cannot be run until CoreUObject/PluginManager have been initialized. */
	void OnCoreUObjectInitialized();

	/**
	 * Given a content path return the consistently-formatted RelativePath and AbsolutePath, suitable for lookup based only on text
	 * The RelativePath is consistent with FileManager relative paths.
	 */
	static UE::PackageName::FMountPoint ConstructMountPoint(const FString& RootPath, const FString& ContentPath,
		UE::PackageName::EMountFlags Flags);

	void InsertMountPoint(const FString& RootPath, const FString& ContentPath);

	/** This will remove a previously inserted mount point. */
	void RemoveMountPoint(const FString& RootPath, const FString& ContentPath);
	void RemoveMountPoint(const UE::PackageName::FMountPoint& MountPoint);

	/** Checks whether the specific root path is a valid mount point. */
	bool MountPointExists(FStringView RootPath);

private:
#if !UE_BUILD_SHIPPING
	const FAutoConsoleCommand DumpMountPointsCommand;
	const FAutoConsoleCommand RegisterMountPointCommand;
	const FAutoConsoleCommand UnregisterMountPointCommand;
#endif
	
	FLongPackagePathsSingleton();

#if !UE_BUILD_SHIPPING
	void ExecDumpMountPoints(const TArray<FString>& Args);
	void ExecInsertMountPoint(const TArray<FString>& Args);
	void ExecRemoveMountPoint(const TArray<FString>& Args);
#endif
};