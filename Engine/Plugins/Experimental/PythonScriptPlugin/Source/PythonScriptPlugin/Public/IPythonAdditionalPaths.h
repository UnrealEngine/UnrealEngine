// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

/**
 * Interface for managing additional paths added to the Python sys.path via IPythonScriptPlugin (@see IPythonScriptPlugin::GetAdditionalPathsInterface).
 */
class IPythonAdditionalPaths
{
public:
	virtual ~IPythonAdditionalPaths() = default;

	/**
	 * Add the given path to sys.path.
	 * @note This API is designed to add paths outside of the standard UE paths (eg, a plugin that downloads Python scripts to a scratch location), and each path can only have a single owner.
	 *       If the path being added already exists in sys.path then this function will return false, and the requested path is NOT tracked to your owner, and MAY be removed at any point in the future.
	 * 
	 * @param Path				The path to add to sys.path; this must be an absolute path that exists on disk!
	 * @param Owner				An optional name to identify what owns this path (eg, the plugin or system name).
	 * @param MountPointRoot	An optional and valid FPackageName root mount point (eg, "/MyPlugin/Python/AdditionalStuff") to allow types generated from this additional path to have stable names 
	 *							(eg, "/MyPlugin/Python/AdditionalStuff/MyPythonClass_PY.MyPythonClass"), rather than unstable names (eg, "/Engine/PythonTypes.MyPythonClass_0x12345678")
	 * 
	 * @return True if the path was added, or false if it was invalid or already existed on sys.path.
	 */
	virtual bool AddAdditionalPath(const FString& Path, const FName Owner = NAME_None, const FString& MountPointRoot = FString()) = 0;

	/**
	 * Remove the given path from sys.path.
	 *
	 * @param Path	The path to remove from sys.path, as was previously passed to AddAdditionalPath.
	 * @param Owner An optional name to identify what owns this path, as was previously passed to AddAdditionalPath.
	 *
	 * @return True if the path was removed, or false if it wasn't registered.
	 */
	virtual bool RemoveAdditionalPath(const FString& Path, const FName Owner = NAME_None) = 0;

	/**
	 * Remove all paths associated with the given owner.
	 * 
	 * @param Owner	The name of what owns the paths to remove.
	 * 
	 * @return True if the owner existed and we attempted to remove its paths, or false if the owner wasn't registered.
	 */
	virtual bool RemoveAdditionalPaths(const FName Owner) = 0;

	/**
	 * Get any additional paths that have been registered to any owner.
	 * 
	 * @param OutPaths Array to append the additional paths to.
	 */
	virtual void GetAdditionalPaths(TArray<FString>& OutPaths) const = 0;

	/**
	 * Get the additional paths that have been registered to the given owner.
	 * 
	 * @param Owner		The name of what owns the paths to get.
	 * @param OutPaths	Array to append the additional paths to.
	 * 
	 * @return True if the owner existed, or false if the owner wasn't registered.
	 */
	virtual bool GetAdditionalPaths(const FName Owner, TArray<FString>& OutPaths) const = 0;

	/**
	 * Give a filename under an additional path (eg, "D:/AdditionalPath/Foo/Bar.py"), attempt to convert it to the equivalent mount point path (eg, "/MyPlugin/Python/AdditionalStuff/Foo/Bar").
	 * @note This only works for additional paths that specified a MountPointRoot during AddAdditionalPath, and works in the same way as FPackageName::TryConvertFilenameToLongPackageName.
	 * 
	 * @param Filename		The filename to attempt to convert to mount path form; this must be an absolute filename!
	 * @param OutMountPoint	The buffer to append the mount point name to.
	 * 
	 * @return True if the conversion was possible, or false otherwise.
	 */
	virtual bool TryConvertFilenameToAdditionalPathMountPoint(FStringView Filename, FString& OutMountPoint) const = 0;
	virtual bool TryConvertFilenameToAdditionalPathMountPoint(FStringView Filename, FStringBuilderBase& OutMountPoint) const = 0;
};
