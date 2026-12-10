// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LooseFilesCookArtifactView.h"
#include "HAL/PlatformFileManager.h"

bool FLooseFilesCookArtifactView::FileExists(const TCHAR* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().FileExists(Filename);
}

int64 FLooseFilesCookArtifactView::FileSize(const TCHAR* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().FileSize(Filename);
}

IFileHandle* FLooseFilesCookArtifactView::OpenRead(const TCHAR* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().OpenRead(Filename);
}

bool FLooseFilesCookArtifactView::Delete(const TCHAR* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().DeleteFile(Filename);
}

bool FLooseFilesCookArtifactView::DirectoryExists(const TCHAR* Directory)
{
	return FPlatformFileManager::Get().GetPlatformFile().DirectoryExists(Directory);
}

bool FLooseFilesCookArtifactView::DeleteDirectory(const TCHAR* Directory, bool bRequireExists, bool bTree)
{
	bool bExists = DirectoryExists(Directory);
	if (!bExists)
	{
		return !bRequireExists;
	}

	if (bTree)
	{
		return FPlatformFileManager::Get().GetPlatformFile().DeleteDirectoryRecursively(Directory);
	}
	else
	{
		return FPlatformFileManager::Get().GetPlatformFile().DeleteDirectory(Directory);
	}
}

bool FLooseFilesCookArtifactView::IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor)
{
	return FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(Directory, Visitor);
}

TOptional<FIoHash> FLooseFilesCookArtifactView::GetStorageServerHash(const TCHAR* Filename)
{
	if (!FileExists(Filename))
	{
		return {};
	}

	return FIoHash::Zero;
}
