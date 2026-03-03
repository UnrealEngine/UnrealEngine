// Copyright Epic Games, Inc. All Rights Reserved.

#include "Command.h"

#include "HAL/FileManager.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/OnDemandToc.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Misc/Paths.h"

namespace UE::IoStore::Tool
{

////////////////////////////////////////////////////////////////////////////////
static int32 ResaveTocEntry(const FContext& Context)
{
	GPrintLogCategory = false;
	GPrintLogVerbosity = false;
	GPrintLogTimes = ELogTimes::None;

	IFileManager& Ifm = IFileManager::Get();
	TArray<FString> FilePaths;

	if (FString Path = FString(Context.Get<FStringView>(TEXT("-Path"))); !Path.IsEmpty())
	{
		FilePaths.Add(MoveTemp(Path));
	}
	else if (FString Directory = FString(Context.Get<FStringView>(TEXT("-Directory"))); !Directory.IsEmpty())
	{
		TArray<FString> Filenames;
		Ifm.FindFiles(Filenames, *Directory, UE::IoStore::Serialization::FOnDemandFileExt::Toc);

		for (const FString& Filename : Filenames)
		{
			FilePaths.Add(Directory / Filename);
		}
	}

	if (FilePaths.IsEmpty())
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Specify a filename or a directory."));
		return -1;
	}

	int32 Result = 0;
	for (const FString& FilePath : FilePaths)
	{
		UE::IoStore::FOnDemandToc LegacyToc;
		{
			TUniquePtr<FArchive> Ar(Ifm.CreateFileReader(*FilePath));
			if (Ar.IsValid() == false)
			{
				UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to open '%s'"), *FilePath);
				Result = -1;
				continue;
			}
			*Ar << LegacyToc;

			if (Ar->IsError())
			{
				UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to load legacy TOC '%s'"), *FilePath);
				Result = -1;
				continue;
			}

			UE_LOG(LogIoStoreOnDemand, Display, TEXT("Loaded legacy TOC '%s' (%.2lf KB)"),
				*FilePath, double(Ar->Tell()) / 1024.0);
		}

		FString BackupPath = FPaths::ChangeExtension(FilePath, TEXT("backup"));
		if (Ifm.Move(*BackupPath, *FilePath) == false)
		{
			UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to backup file '%s' -> '%s'"), *FilePath, *BackupPath);
			Result = -1;
			continue;
		}

		UE::IoStore::Serialization::FOnDemandTocWriter Writer;
		if (TIoStatusOr<uint64> Status = Writer.Write(LegacyToc, FilePath); Status.IsOk())
		{
			Ifm.Delete(*BackupPath, false, true, true);
			UE_LOG(LogIoStoreOnDemand, Display, TEXT("Successfully resaved '%s' (%.2lf KB)"),
				*FilePath, double(Status.ConsumeValueOrDie()) / 1024.0);
		}
		else
		{
			Ifm.Delete(*FilePath, false, true, true);
			if (Ifm.Move(*FilePath, *BackupPath) == false)
			{
				UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to move file '%s' -> '%s'"), *BackupPath, *FilePath);
			}

			UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to resave file '%s', reason: %s"),
				*FilePath, *Status.Status().ToString());
			Result = -1;
		}
	}

	return Result;
}

////////////////////////////////////////////////////////////////////////////////
static FCommand ResaveTocCommand(
	ResaveTocEntry,
	TEXT("ResaveToc"),
	TEXT("Resaves a serialized on-demand TOC file to the latest format"),
	{
		TArgument<FStringView>(TEXT("-Path"), TEXT("Path to a .uondemandtoc file")),
		TArgument<FStringView>(TEXT("-Directory"), TEXT("Directory to one or more .uondemandtoc file(s)")),
	}
);

} // namespace UE::IoStore::Tool
