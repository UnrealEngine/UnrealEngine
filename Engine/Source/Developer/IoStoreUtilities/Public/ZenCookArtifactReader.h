// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CookArtifactReaderCommon.h"
#include "Templates/UniquePtr.h"

class IStorageServerPlatformFile;

namespace UE::Zen { class FScopeZenService; }

class FZenCookArtifactReader
	: public FCookArtifactReaderCommon
{
public:
	IOSTOREUTILITIES_API FZenCookArtifactReader(const FString& InputPath,
												const FString& MetadataDirectoryPath, 
												const ITargetPlatform* TargetPlatform);
	IOSTOREUTILITIES_API virtual ~FZenCookArtifactReader();
	IOSTOREUTILITIES_API void InitializeConnection();
	IOSTOREUTILITIES_API void Initialize(bool bCleanBuild) override;

	IOSTOREUTILITIES_API bool FileExists(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API int64 FileSize(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API IFileHandle* OpenRead(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API bool Delete(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API bool DeleteDirectory(const TCHAR* Directory, bool bRequireExists = false, bool bTree = false) override;
	IOSTOREUTILITIES_API bool DirectoryExists(const TCHAR* Directory) override;
	IOSTOREUTILITIES_API TOptional<FIoHash> GetStorageServerHash(const TCHAR* Filename) override;

	IOSTOREUTILITIES_API bool IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor) override;
private:
#if !UE_BUILD_SHIPPING
	void MarkFileDeleted(const FString& Filename);
	bool IsFileDeleted(const FString& Filename);
	bool MakeStorageServerPath(const TCHAR* Filename, FString& OutFilename) const;

	TUniquePtr<UE::Zen::FScopeZenService> ScopeZenService;
	FString ZenRootPath;
	TUniquePtr<IStorageServerPlatformFile> StorageServerPlatformFile;
	TSet<FString> DeletedFiles;
	TSet<FString> DeletedDirectories;
#endif // !UE_BUILD_SHIPPING
};
