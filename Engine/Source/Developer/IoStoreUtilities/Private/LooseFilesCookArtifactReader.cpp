// Copyright Epic Games, Inc. All Rights Reserved.

#include "LooseFilesCookArtifactReader.h"
#include "HAL/PlatformFileManager.h"

bool FLooseFilesCookArtifactReader::FileExists(const TCHAR* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().FileExists(Filename);
}

int64 FLooseFilesCookArtifactReader::FileSize(const TCHAR* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().FileSize(Filename);
}

IFileHandle* FLooseFilesCookArtifactReader::OpenRead(const TCHAR* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().OpenRead(Filename);
}

bool FLooseFilesCookArtifactReader::Delete(const TCHAR* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().DeleteFile(Filename);
}

bool FLooseFilesCookArtifactReader::DirectoryExists(const TCHAR* Directory)
{
	return FPlatformFileManager::Get().GetPlatformFile().DirectoryExists(Directory);
}

bool FLooseFilesCookArtifactReader::DeleteDirectory(const TCHAR* Directory, bool bRequireExists, bool bTree)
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

bool FLooseFilesCookArtifactReader::IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor)
{
	return FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(Directory, Visitor);
}

TOptional<FIoHash> FLooseFilesCookArtifactReader::GetStorageServerHash(const TCHAR* Filename)
{
	if (!FileExists(Filename))
	{
		return {};
	}

	return FIoHash::Zero;
}
