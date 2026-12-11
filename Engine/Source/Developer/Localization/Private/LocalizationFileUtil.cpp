// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationFileUtil.h"

#include "Hash/xxhash.h"
#include "HAL/FileManager.h"
#include "LocalizationSourceControlUtil.h"
#include "Logging/LogMacros.h"
#include "Memory/MemoryView.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationFileUtil, Log, All);

namespace UE::Localization::FileUtil::Private
{

/** @see FScopedDryRun. Read by every write, which steps make in parallel, and written only between runs. */
static std::atomic<bool> bDryRun = false;

/** The file a dry run reads in place of the given one, without saying so. @see ResolveReadPath */
static FString ResolveDryRunReadPath(const FString& Filename, bool& bOutIsStale)
{
	bOutIsStale = false;

	const FString DryRunFilename = GetDryRunPath(Filename);
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.FileExists(*DryRunFilename))
	{
		return Filename;
	}

	// A real file newer than its dry run version was changed since, by a sync or a real run, so the dry run version
	// no longer follows from it
	if (FileManager.FileExists(*Filename) && FileManager.GetTimeStamp(*DryRunFilename) < FileManager.GetTimeStamp(*Filename))
	{
		bOutIsStale = true;
		return Filename;
	}

	return DryRunFilename;
}

bool WriteFileIfModified(const FString& Filename, TFunctionRef<bool(const FString&)> WriteFunc, TFunctionRef<uint64(const FString&)> HashFunc, ILocFileNotifies* LocFileNotifies)
{
	const bool bIsDryRun = Private::bDryRun;
	const FString TargetFilename = bIsDryRun ? GetDryRunPath(Filename) : Filename;
	const FString TempFilename = TargetFilename + TEXTVIEW(".tmp");

	if (!WriteFunc(TempFilename))
	{
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();

	ON_SCOPE_EXIT
	{
		FileManager.Delete(*TempFilename);
	};

	// Compared with what a later step would read, so a dry run step that produces what is already there writes nothing
	bool bUnusedIsStale = false;
	const FString CurrentFilename = bIsDryRun ? ResolveDryRunReadPath(Filename, bUnusedIsStale) : Filename;
	const uint64 CurrentHash = HashFunc(CurrentFilename);
	const uint64 NewHash = HashFunc(TempFilename);

	if (CurrentHash == NewHash && FileManager.FileExists(*CurrentFilename))
	{
		return true;
	}

	if (bIsDryRun)
	{
		const bool bUpdatedDryRunFile = FileManager.Move(*TargetFilename, *TempFilename);
		if (bUpdatedDryRunFile)
		{
			UE_LOGF(LogLocalizationFileUtil, Display, "Dry run: wrote '%ls' in place of '%ls'.", *TargetFilename, *Filename);
		}
		return bUpdatedDryRunFile;
	}

	if (LocFileNotifies)
	{
		LocFileNotifies->PreFileWrite(Filename);
	}

	const bool bUpdatedFile = FileManager.Move(*Filename, *TempFilename);
	
	if (LocFileNotifies)
	{
		LocFileNotifies->PostFileWrite(Filename);
	}
	
	return bUpdatedFile;
}
	
}

UE::Localization::FileUtil::FScopedDryRun::FScopedDryRun(const bool bInDryRun)
	: bPreviousDryRun(Private::bDryRun)
{
	Private::bDryRun = bInDryRun;
}

UE::Localization::FileUtil::FScopedDryRun::~FScopedDryRun()
{
	Private::bDryRun = bPreviousDryRun;
}

bool UE::Localization::FileUtil::IsDryRun()
{
	return Private::bDryRun;
}

FString UE::Localization::FileUtil::GetDryRunPath(const FString& Filename)
{
	return FPaths::GetPath(Filename) / (FPaths::GetBaseFilename(Filename) + DryRunSuffix + FPaths::GetExtension(Filename, /*bIncludeDot*/true));
}

FString UE::Localization::FileUtil::ResolveReadPath(const FString& Filename)
{
	if (!Private::bDryRun)
	{
		return Filename;
	}

	bool bIsStale = false;
	FString ReadFilename = Private::ResolveDryRunReadPath(Filename, bIsStale);
	if (bIsStale)
	{
		UE_LOGF(LogLocalizationFileUtil, Warning, "Dry run: '%ls' is older than '%ls', so it is left over from an earlier run and the real file is read instead.", *GetDryRunPath(Filename), *Filename);
	}
	else if (ReadFilename != Filename)
	{
		UE_LOGF(LogLocalizationFileUtil, Display, "Dry run: reading '%ls' in place of '%ls'.", *ReadFilename, *Filename);
	}
	else if (IFileManager::Get().FileExists(*Filename))
	{
		UE_LOGF(LogLocalizationFileUtil, Display, "Dry run: no earlier step wrote '%ls', so the real file is read.", *GetDryRunPath(Filename));
	}
	return ReadFilename;
}

int32 UE::Localization::FileUtil::DeleteDryRunFiles(const FString& Directory, const bool bRecursive, int32* OutNumFailed)
{
	static const TCHAR* DryRunExtensions[] =
	{
		TEXT(".manifest"),
		TEXT(".archive"),
		TEXT(".po"),
		TEXT(".locres"),
		TEXT(".locmeta"),
		TEXT(".csv"),
		TEXT(".txt"),
		TEXT(".locrecord"),
	};

	if (OutNumFailed)
	{
		*OutNumFailed = 0;
	}

	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.DirectoryExists(*Directory))
	{
		return 0;
	}

	int32 NumDeleted = 0;
	for (const TCHAR* DryRunExtension : DryRunExtensions)
	{
		const FString Wildcard = FString(TEXT("*")) + DryRunSuffix + DryRunExtension;

		TArray<FString> DryRunFiles;
		if (bRecursive)
		{
			FileManager.FindFilesRecursive(DryRunFiles, *Directory, *Wildcard, /*Files*/true, /*Directories*/false);
		}
		else
		{
			FileManager.FindFiles(DryRunFiles, *(Directory / Wildcard), /*Files*/true, /*Directories*/false);
			for (FString& DryRunFile : DryRunFiles)
			{
				DryRunFile = Directory / DryRunFile;
			}
		}

		for (const FString& DryRunFile : DryRunFiles)
		{
			if (FileManager.Delete(*DryRunFile, /*RequireExists*/false, /*EvenReadOnly*/true))
			{
				UE_LOGF(LogLocalizationFileUtil, Display, "Deleted dry run file '%ls'.", *DryRunFile);
				++NumDeleted;
			}
			else
			{
				UE_LOGF(LogLocalizationFileUtil, Warning, "Could not delete dry run file '%ls'.", *DryRunFile);
				if (OutNumFailed)
				{
					++*OutNumFailed;
				}
			}
		}
	}

	return NumDeleted;
}

uint64 UE::Localization::FileUtil::BinaryHash(const FString& Filename)
{
	FXxHash64Builder HashBuilder;
	if (FPaths::FileExists(Filename))
	{
		FFileHelper::LoadFileInBlocks(Filename, 
			[&HashBuilder](FMemoryView Block)
			{
				HashBuilder.Update(Block);
			});
	}
	return HashBuilder.Finalize().Hash;
}

uint64 UE::Localization::FileUtil::TextHash(const FString& Filename)
{
	FXxHash64Builder HashBuilder;
	if (FPaths::FileExists(Filename))
	{
		FFileHelper::LoadFileToStringWithLineVisitor(*Filename,
			[&HashBuilder](FStringView Line)
			{
				HashBuilder.Update(Line.GetData(), Line.Len() * sizeof(TCHAR));
			});
	}
	return HashBuilder.Finalize().Hash;
}

uint64 UE::Localization::FileUtil::PortableObjectHash(const FString& Filename)
{
	FXxHash64Builder HashBuilder;
	if (FPaths::FileExists(Filename))
	{
		// Don't include the PO file header in the hash as it contains transient information (like timestamps) that we don't care about
		bool bSkippingPOFileHeader = true;

		FFileHelper::LoadFileToStringWithLineVisitor(*Filename,
			[&bSkippingPOFileHeader, &HashBuilder](FStringView Line)
			{
				if (bSkippingPOFileHeader)
				{
					// PO file headers end on the first empty line in the file
					bSkippingPOFileHeader = !Line.IsEmpty();
					return;
				}
				HashBuilder.Update(Line.GetData(), Line.Len() * sizeof(TCHAR));
			});
	}
	return HashBuilder.Finalize().Hash;
}

bool UE::Localization::FileUtil::WriteFileIfModified(const FString& Filename, TFunctionRef<bool(const FString&)> WriteFunc, TFunctionRef<uint64(const FString&)> HashFunc)
{
	return Private::WriteFileIfModified(Filename, WriteFunc, HashFunc, nullptr);
}

bool UE::Localization::FileUtil::WriteFileIfModified(const FString& Filename, TFunctionRef<bool(const FString&)> WriteFunc, TFunctionRef<uint64(const FString&)> HashFunc, const TSharedPtr<FLocalizationSCC>& SourceControlInfo)
{
	FLocFileSCCNotifies LocFileNotifies{SourceControlInfo};
	return Private::WriteFileIfModified(Filename, WriteFunc, HashFunc, &LocFileNotifies);
}

bool UE::Localization::FileUtil::WriteFileIfModified(const FString& Filename, TFunctionRef<bool(const FString&)> WriteFunc, TFunctionRef<uint64(const FString&)> HashFunc, const TSharedPtr<ILocFileNotifies>& LocFileNotifies)
{
	return Private::WriteFileIfModified(Filename, WriteFunc, HashFunc, LocFileNotifies.Get());
}
