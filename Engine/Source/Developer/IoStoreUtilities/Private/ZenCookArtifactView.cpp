// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ZenCookArtifactView.h"

#include "Experimental/ZenServerInterface.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "StorageServerClientModule.h"
#include "ZenStoreHttpClient.h"

FZenCookArtifactView::FZenCookArtifactView(
	const FString& InputPath, 
	const FString& InMetadataDirectoryPath, 
	const ITargetPlatform* InTargetPlatform
)
#if !UE_BUILD_SHIPPING
	: ScopeZenService(MakeUnique<UE::Zen::FScopeZenService>())
	, ZenRootPath(InputPath)
	, StorageServerPlatformFile(nullptr)
{
}
#else
{
}
#endif // !UE_BUILD_SHIPPING

FZenCookArtifactView::~FZenCookArtifactView()
{
}

void FZenCookArtifactView::InitializeConnection()
{
#if !UE_BUILD_SHIPPING
	if (StorageServerPlatformFile)
	{
		return;
	}

	StorageServerPlatformFile.Reset(IStorageServerClientModule::Get().TryCreateCustomPlatformFile(*ZenRootPath,
		&FPlatformFileManager::Get().GetPlatformFile()));
	if (StorageServerPlatformFile)
	{
		StorageServerPlatformFile->SetLowerLevel(nullptr);
	}
#endif
}

void FZenCookArtifactView::Initialize(bool bCleanBuild)
{
	InitializeConnection();
#if !UE_BUILD_SHIPPING
	if (bCleanBuild && StorageServerPlatformFile)
	{
		StorageServerPlatformFile->UpdateFileList();
	}
#endif
}

bool FZenCookArtifactView::FileExists(const TCHAR* Filename)
{
#if !UE_BUILD_SHIPPING
	if (IsFileDeleted(Filename))
	{
		return false;
	}

	if (StorageServerPlatformFile)
	{
		FString StandardFilename;
		if (MakeStorageServerPath(Filename, StandardFilename) && (StorageServerPlatformFile->FileSize(*StandardFilename) >= 0))
		{
			return StorageServerPlatformFile->FileExists(*StandardFilename);
		}
	}
#endif // !UE_BUILD_SHIPPING

	return false;
}

int64 FZenCookArtifactView::FileSize(const TCHAR* Filename)
{
#if !UE_BUILD_SHIPPING
	if (IsFileDeleted(Filename))
	{
		return -1;
	}

	if (StorageServerPlatformFile)
	{
		FString StandardFilename;
		if (MakeStorageServerPath(Filename, StandardFilename))
		{
			return StorageServerPlatformFile->FileSize(*StandardFilename);
		}
	}
#endif // !UE_BUILD_SHIPPING

	return -1;
}

IFileHandle* FZenCookArtifactView::OpenRead(const TCHAR* Filename)
{
#if !UE_BUILD_SHIPPING
	if (IsFileDeleted(Filename))
	{
		return nullptr;
	}

	if (StorageServerPlatformFile)
	{
		FString StandardFilename;
		if (MakeStorageServerPath(Filename, StandardFilename) && (StorageServerPlatformFile->FileSize(*StandardFilename) >= 0))
		{
			return StorageServerPlatformFile->OpenRead(*StandardFilename);
		}
	}
#endif // !UE_BUILD_SHIPPING

	return nullptr;
}

#if !UE_BUILD_SHIPPING
void FZenCookArtifactView::MarkFileDeleted(const FString& Filename)
{
	DeletedFiles.Emplace(FPaths::CreateStandardFilename(Filename));
}

bool FZenCookArtifactView::IsFileDeleted(const FString& Filename)
{
	return DeletedFiles.Contains(FPaths::CreateStandardFilename(Filename));
}
#endif

bool FZenCookArtifactView::Delete(const TCHAR* Filename)
{
#if !UE_BUILD_SHIPPING
	if (FileExists(Filename))
	{
		MarkFileDeleted(Filename);
		return true;
	}
#endif

	return false;
}

TOptional<FIoHash> FZenCookArtifactView::GetStorageServerHash(const TCHAR* Filename)
{
	TUniquePtr<FArchive> Reader(CreateFileReader(Filename));

	if (!Reader)
	{
		return {};
	}

	int64 TotalSize = Reader->TotalSize();
	if (TotalSize <= 0)
	{
		return {};
	}

	FIoBuffer FileBuffer(TotalSize);
	Reader->Serialize(FileBuffer.GetData(), TotalSize);
	Reader->Close();

	return FIoHash::HashBuffer(FileBuffer.GetData(), FileBuffer.GetSize());
}

#if !UE_BUILD_SHIPPING
static FString MakeLocalPath(const FString& Filename, const FString& ZenRoot)
{
	static FString ProjectPrefix = FString::Printf(TEXT("%s/"), FApp::GetProjectName());
	FString LocalPath = Filename;
	if (Filename.StartsWith(*FPaths::ProjectDir()))
	{
		return ZenRoot / ProjectPrefix / Filename.RightChop(FPaths::ProjectDir().Len());
	}
	else
	{
		constexpr int PrefixLen = 9; /* strlen(../../../) */
		return ZenRoot / Filename.RightChop(PrefixLen);
	}
}
#endif

bool FZenCookArtifactView::IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor)
{
	bool bRetVal = false;

#if !UE_BUILD_SHIPPING
	TMap<FString, bool> Entries;
	FMergingVisitor MergingVisitor(Entries);

	if (StorageServerPlatformFile)
	{
		FString StandardDirectory;
		if (MakeStorageServerPath(Directory, StandardDirectory))
		{
			bRetVal = StorageServerPlatformFile->IterateDirectory(*StandardDirectory, MergingVisitor);
		}
	}

	for (const TPair<FString, bool>& Entry : Entries)
	{
		FString LocalPath = MakeLocalPath(Entry.Key, ZenRootPath);
		if (!IsFileDeleted(LocalPath))
		{
			if (!Visitor.CallShouldVisitAndVisit(*LocalPath, Entry.Value))
			{
				return false;
			}
		}
	}
#endif // !UE_BUILD_SHIPPING

	return bRetVal;
}

bool FZenCookArtifactView::DirectoryExists(const TCHAR* Directory)
{
#if !UE_BUILD_SHIPPING
	if (IsFileDeleted(Directory))
	{
		return false;
	}

	if (StorageServerPlatformFile)
	{
		FString StandardDirectory;
		if (MakeStorageServerPath(Directory, StandardDirectory) && StorageServerPlatformFile->DirectoryExists(*StandardDirectory))
		{
			return true;
		}
	}
#endif

	return false;
}

bool FZenCookArtifactView::DeleteDirectory(const TCHAR* Directory, bool bRequireExists, bool bTree)
{
#if !UE_BUILD_SHIPPING
	if (StorageServerPlatformFile)
	{
		// Slightly duplicated DirectoryExists rather than calling it explicitly to avoid calling MakeStorageServerPath twice
		bool bExists = false;
		FString StandardDirectory;

		if (!IsFileDeleted(Directory)
			&& MakeStorageServerPath(Directory, StandardDirectory)
			&& StorageServerPlatformFile->DirectoryExists(*StandardDirectory))
		{
			bExists = true;
		}

		if (!bExists)
		{
			return !bRequireExists;
		}

		TMap<FString, bool> Entries;
		FMergingVisitor Visitor(Entries);

		if (bTree)
		{
			StorageServerPlatformFile->IterateDirectoryRecursively(*StandardDirectory, Visitor);
			for (const TPair<FString, bool>& Entry : Entries)
			{
				MarkFileDeleted(MakeLocalPath(Entry.Key, ZenRootPath));
			}

			MarkFileDeleted(MakeLocalPath(StandardDirectory, ZenRootPath));
			return true;
		}
		else
		{
			StorageServerPlatformFile->IterateDirectory(*StandardDirectory, Visitor);
			if (!Entries.IsEmpty())
			{
				for (const TPair<FString, bool>& Entry : Entries)
				{
					if (!IsFileDeleted(MakeLocalPath(Entry.Key, ZenRootPath)))
					{
						return false;
					}
				}
			}

			MarkFileDeleted(MakeLocalPath(StandardDirectory, ZenRootPath));
			return true;
		}
	}
#endif

	return false;
}

#if !UE_BUILD_SHIPPING
bool FZenCookArtifactView::MakeStorageServerPath(const TCHAR* Filename, FString& OutFilename) const
{
	OutFilename = Filename;
	if (FPaths::IsUnderDirectory(OutFilename, ZenRootPath) && FPaths::MakePathRelativeTo(OutFilename, *ZenRootPath))
	{
		static FString ProjectPrefix = FString::Printf(TEXT("%s/"), FApp::GetProjectName());
		if (OutFilename.StartsWith(*ProjectPrefix))
		{
			OutFilename.RightChopInline(ProjectPrefix.Len());
			OutFilename.InsertAt(0, *FPaths::ProjectDir());
		}
		else
		{
			OutFilename.InsertAt(0, "../../../");
		}
		return true;
	}
	return false;
}
#endif // !UE_BUILD_SHIPPING