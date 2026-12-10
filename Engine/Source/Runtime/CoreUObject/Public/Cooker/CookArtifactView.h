// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR || IS_PROGRAM

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "IO/IoHash.h"
#include "Misc/Optional.h"

class FArchive;

namespace UE::Cook
{

/**
 * An interface for reading and deleting files that can be provided either from disk or from ZenServer storage of incremental cook
 * artifacts. Paths passed to this interface should be the same as the on-disk location of the artifacts during a cook,
 * e.g. ICookInfo.GetCookMetadataOutputFolder(TargetPlatform).
 */
class ICookArtifactView
{
public:
	virtual ~ICookArtifactView() = default;

	virtual void Initialize(bool bCleanBuild) {}
	
	virtual bool FileExists(const TCHAR* Filename) = 0;
	virtual int64 FileSize(const TCHAR* Filename) = 0;
	virtual IFileHandle* OpenRead(const TCHAR* Filename) = 0;
	virtual bool Delete(const TCHAR* Filename) = 0;
	virtual bool DeleteDirectory(const TCHAR* Directory, bool bRequireExists = false, bool bTree = false) = 0;
	virtual bool DirectoryExists(const TCHAR* Directory) = 0;

	// Retrieves the hash of the file if it's read as a Zen attachment, or FIoHash::Zero
	// if it's read from the filesystem. This is necessary information for when we submit
	// information about files produced by the cook to Zen - if Zen already knows about the
	// file, we must provide its hash, but if it's a filesystem file, that is marked by a 
	// zero hash.
	virtual TOptional<FIoHash> GetStorageServerHash(const TCHAR* Filename) = 0;

	virtual bool IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor) = 0;

	// Utilities
	virtual FArchive* CreateFileReader(const TCHAR* Filename) = 0;
	virtual bool IterateDirectoryRecursively(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor) = 0;
	virtual void FindFiles(TArray<FString>& Result, const TCHAR* Filename, bool Files, bool Directories) = 0;
	virtual void FindFiles(TArray<FString>& FoundFiles, const TCHAR* Directory, const TCHAR* FileExtension = nullptr) = 0;
};

} // namespace UE::Cook

#endif // WITH_EDITOR