// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CookArtifactViewCommon.h"

class FLooseFilesCookArtifactView
	: public FCookArtifactViewCommon
{
public:
	FLooseFilesCookArtifactView() = default;

	IOSTOREUTILITIES_API bool FileExists(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API int64 FileSize(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API IFileHandle* OpenRead(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API bool Delete(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API bool DeleteDirectory(const TCHAR* Directory, bool bRequireExists = false, bool bTree = false) override;
	IOSTOREUTILITIES_API bool DirectoryExists(const TCHAR* Directory) override;
	IOSTOREUTILITIES_API TOptional<FIoHash> GetStorageServerHash(const TCHAR* Filename) override;

	IOSTOREUTILITIES_API bool IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor) override;
};
