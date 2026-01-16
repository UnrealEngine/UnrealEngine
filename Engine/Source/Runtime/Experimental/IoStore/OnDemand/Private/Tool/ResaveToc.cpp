// Copyright Epic Games, Inc. All Rights Reserved.

#if defined(UE_WITH_IAS_TOOL)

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
	GPrintLogCategory = GPrintLogVerbosity = false;
	GPrintLogTimes = ELogTimes::None;

	FString FilePath = FString(Context.Get<FStringView>(TEXT("-Path")));
	if (FilePath.IsEmpty())
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Invalid filename"));
		return -1;
	}

	IFileManager& Ifm = IFileManager::Get();
	
	int64 LegacyTocSize = 0;
	FOnDemandToc LegacyToc;
	{
		TUniquePtr<FArchive> Ar(Ifm.CreateFileReader(*FilePath));
		if (Ar.IsValid() == false)
		{
			UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to open '%s'"), *FilePath);
			return -1;
		}
		*Ar << LegacyToc;
		LegacyTocSize = int64(Ar->Tell());

		if (Ar->IsError())
		{
			UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to serialize legacy TOC '%s'"), *FilePath);
			return -1;
		}
	}

	UE_LOG(LogIoStoreOnDemand, Display, TEXT("Loaded legacy TOC '%s' (%.2lf KB)"),
		*FilePath, double(LegacyTocSize) / 1024.0);

	FString TmpPath = FPaths::ChangeExtension(FilePath, TEXT("tmp"));
	if (Ifm.Move(*TmpPath, *FilePath) == false)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to move file '%s' -> '%s'"), *FilePath, *TmpPath);
		return -1;
	}

	UE::IoStore::Serialization::FOnDemandTocWriter Writer;
	if (TIoStatusOr<uint64> Status = Writer.Write(LegacyToc, FilePath); !Status.IsOk())
	{
		Ifm.Delete(*FilePath, false, true, true);
		if (Ifm.Move(*FilePath, *TmpPath) == false)
		{
			UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to move file '%s' -> '%s'"), *TmpPath, *FilePath);
		}

		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to resave file '%s', reason: %s"),
			*FilePath, *Status.Status().ToString());
		return -1;
	}
	else
	{
		Ifm.Delete(*TmpPath, false, true, true);
		UE_LOG(LogIoStoreOnDemand, Display, TEXT("Successfully resaved '%s' (%.2lf KB)"),
			*FilePath, double(Status.ConsumeValueOrDie()) / 1024.0);
	}

	return 0;
}

////////////////////////////////////////////////////////////////////////////////
static FCommand ResaveTocCommand(
	ResaveTocEntry,
	TEXT("ResaveToc"),
	TEXT("Resaves a serialized on-demand TOC file to the latest format"),
	{
		TArgument<FStringView>(TEXT("-Path"), TEXT("Path to a .uondemandtoc file")),
	}
);

} // namespace UE::IoStore::Tool

#endif // UE_WITH_IAS_TOOL
