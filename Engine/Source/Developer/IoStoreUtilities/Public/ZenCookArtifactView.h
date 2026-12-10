// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CookArtifactViewCommon.h"
#include "Templates/UniquePtr.h"

class IStorageServerPlatformFile;

namespace UE::Zen { class FScopeZenService; }

class FZenCookArtifactView
	: public FCookArtifactViewCommon
{
public:
	IOSTOREUTILITIES_API FZenCookArtifactView(const FString& InputPath,
												const FString& MetadataDirectoryPath, 
												const ITargetPlatform* TargetPlatform);
	IOSTOREUTILITIES_API virtual ~FZenCookArtifactView();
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
#endif // !UE_BUILD_SHIPPING
};
