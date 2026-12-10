// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UnrealFileSystem.h"
#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformFileManager.h"
#include "ULangUEUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace uLang
{
// POPULATE an array with all the items found in a given directory
void GetDirectoryItems(const FString& CurPath, ::TArray<FString>& CurPathChildren)
{
	FString PathToSearch = CurPath;
	PathToSearch.Append("/*");
	CurPathChildren.Reserve(64);
	IFileManager::Get().FindFiles(CurPathChildren, *PathToSearch, true /*Find files */, true /* and find directories */);
}

// Run the provided CFileDirectoryVisitor for a given directory and file/directory name
bool StatFileAndRunVisitor(const FString& CurPath, const FString& EntryName, FString& OutFullFilePath, const CUnrealFileSystem::CFileDirectoryVisitor& Visitor)
{
	OutFullFilePath = CurPath;
	OutFullFilePath.Append("/");
	OutFullFilePath.Append(EntryName);
	const bool bIsFile = IFileManager::Get().FileExists(*OutFullFilePath);
	Visitor(FULangConversionUtils::FStringToULangStr(EntryName).AsCString(), FULangConversionUtils::FStringToULangStr(CurPath).AsCString(), !bIsFile);
	
	return bIsFile;
}

bool CUnrealFileSystem::IterateDirectory(const char* Directory, bool bRecursive, const CFileDirectoryVisitor& Visitor, bool bIsVisitorThreadSafe)
{
	const FString InDirectory = UTF8_TO_TCHAR(Directory);
	if (!IFileManager::Get().DirectoryExists(*InDirectory))
	{
		return false;
	}

	FString FullChildPath;
	::TArray<FString> CurPathChildren;
	if (!bRecursive)
	{
		GetDirectoryItems(InDirectory, CurPathChildren);
		for (const FString& EntryName : CurPathChildren)
		{
			StatFileAndRunVisitor(InDirectory, EntryName, FullChildPath, Visitor);
		}
	}
	else
	{
		::TArray<FString> Stack;
		Stack.Reserve(64);
		Stack.Add(InDirectory);

		while (!Stack.IsEmpty())
		{
			const FString CurPath = Stack.Pop();
			CurPathChildren.Empty(); 
			GetDirectoryItems(CurPath, CurPathChildren);
			for (const FString& EntryName : CurPathChildren)
			{
				const bool bIsFile = StatFileAndRunVisitor(CurPath, EntryName, FullChildPath, Visitor);
				if (!bIsFile)
				{
					Stack.Add(FullChildPath);
				}
			}
		}
	}

	return true;
}

bool CUnrealFileSystem::FileRead(const char* FilePath, const CFileMemAllocator& Allocator)
{	
	if (FArchive* File = IFileManager::Get().CreateFileReader(UTF8_TO_TCHAR(FilePath)))
	{
		FString FileString;
		FFileHelper::LoadFileToString(FileString, *File);
		uLang::CUTF8String uLangFileString = FULangConversionUtils::FStringToULangStr(FileString);
		const char* CStr = uLangFileString.AsCString();
		const int64 FileSize = File->Tell();
		if (FileSize > 0)
		{
			void* AllocatedMemory = Allocator(FileSize);
			memcpy(AllocatedMemory, (void*) CStr, FileSize);
		}
		File->Close(); 
	}
	else
	{
		return false;
	}

	return true;
}

bool CUnrealFileSystem::FileWrite(const char* FilePath, const char* Output, const size_t ByteSize, const IFileSystem::EWriteFlags WriteFlags)
{
	uint32_t Flags = 0;
	if (WriteFlags & IFileSystem::EWriteFlags::EvenIfReadOnly)
	{
		Flags |= EFileWrite::FILEWRITE_EvenIfReadOnly;
	}
	return FFileHelper::SaveStringToFile(UTF8_TO_TCHAR(Output), UTF8_TO_TCHAR(FilePath), FFileHelper::EEncodingOptions::AutoDetect, &IFileManager::Get(), Flags);
}

bool CUnrealFileSystem::DeleteFile(const char* FilePath)
{	
	return IFileManager::Get().Delete(UTF8_TO_TCHAR(FilePath));
}

bool CUnrealFileSystem::IsFileNewer(const char* FilePath, const char* ComparisonPath)
{
	return Unimplemented();
}

bool CUnrealFileSystem::CopyFile(const char* SourcePath, const char* DestinationPath)
{
	return IFileManager::Get().Copy(UTF8_TO_TCHAR(DestinationPath), UTF8_TO_TCHAR(SourcePath), true, false, true, nullptr,
			   EFileRead::FILEREAD_None, EFileWrite::FILEWRITE_None) == ECopyResult::COPY_OK;
}

bool CUnrealFileSystem::DoesFileExist(const char* FilePath)
{
	return IFileManager::Get().FileExists(UTF8_TO_TCHAR(FilePath));
}

bool CUnrealFileSystem::GetFilenameOnDisk(const char* FilePath, CUTF8String& OutFilenameOnDisk)
{
	return Unimplemented();
}

bool CUnrealFileSystem::CreateDirectory(const char* DirPath)
{
	return IFileManager::Get().MakeDirectory(UTF8_TO_TCHAR(DirPath));
}

bool CUnrealFileSystem::DeleteDirectory(const char* DirPath)
{
	return IFileManager::Get().DeleteDirectory(UTF8_TO_TCHAR(DirPath), false, true);
}

bool CUnrealFileSystem::DoesDirectoryExist(const char* DirPath)
{
	return IFileManager::Get().DirectoryExists(UTF8_TO_TCHAR(DirPath));
}

bool CUnrealFileSystem::Move(const char* SourcePath, const char* DestinationPath)
{
	return IFileManager::Get().Move(UTF8_TO_TCHAR(DestinationPath), UTF8_TO_TCHAR(SourcePath), false, false, true);
}

/**
 * Retrieves the path of the user directory designated for temporary files.
 *
 * @param OutDirectory    Storage for the directory path.
 *
 * @return    `true` if the directory was retrieved successfully, `false` otherwise.
 */
bool CUnrealFileSystem::FindTempDir(CUTF8String& OutDir) const
{
	const TCHAR* UserTempDirPath = FPlatformProcess::UserTempDir();
	OutDir = FULangConversionUtils::FStringToULangStr(UserTempDirPath);
	return true;
};

bool CUnrealFileSystem::MakeTempFile(CUTF8String& OutFilename)
{
	CUTF8String TempDirPath;
	const bool bTempDirFound = this->FindTempDir(TempDirPath);
	if (!bTempDirFound)
	{
		return false;
	}
	const FString TempFilename = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("tmp"), TEXT(".tmp"));
	const bool bFileCreated = this->FileWrite(TCHAR_TO_ANSI(*TempFilename), "", 0);
	return bFileCreated;
};

bool CUnrealFileSystem::GetCurrentWorkingDirectory(CUTF8String& OutWorkingDirectory)
{
	OutWorkingDirectory = FULangConversionUtils::FStringToULangStr(FPlatformProcess::GetCurrentWorkingDirectory());
	return true;
}

bool CUnrealFileSystem::SetCurrentWorkingDirectory(const char* DirPath)
{
	return Unimplemented();
}

bool CUnrealFileSystem::IsReadOnly(const char* Filename)
{
	return FPlatformFileManager::Get().GetPlatformFile().IsReadOnly(UTF8_TO_TCHAR(Filename));
}

bool CUnrealFileSystem::SetReadOnly(const char* Filename, const bool bReadOnly)
{
	return FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(UTF8_TO_TCHAR(Filename), true);
}

//~ End IFileSystem interface

bool CUnrealFileSystem::Unimplemented()
{
	ensureAlwaysMsgf(false, TEXT("UNIMPLEMENTED"));
	return false;
}

}	 // namespace uLang
