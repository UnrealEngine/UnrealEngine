// Copyright Epic Games, Inc. All Rights Reserved.

#include "Command.h"
#include "Common.h"

#include "HAL/FileManager.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "S3/S3Client.h"
#include "UploadQueue.h"
#include "Ssl.h"

namespace UE::IoStore::Tool
{

struct FPrimeParams
{
	FString TocPath;
	FString ServiceUrl;
	FString CredentialsFile;
	FString CredentialsFileKeyName;
	FString AccessKey;
	FString SecretKey;
	FString SessionToken;
	int32 MaxConcurrentDownloads = 16;
	int32 RequestRangeSize = 64;
};

struct FPrimeResult
{
	bool Success;
};

FPrimeParams BuildPrimeParams(const FContext& Context)
{
	FPrimeParams Ret;

	Ret.ServiceUrl					= Context.Get<FStringView>(TEXT("-ServiceUrl"),						Ret.ServiceUrl);
	Ret.TocPath						= Context.Get<FStringView>(TEXT("TocPath"),							Ret.TocPath);
	Ret.CredentialsFile             = Context.Get<FStringView>(TEXT("-CredentialsFile"),				Ret.CredentialsFile);
	Ret.CredentialsFileKeyName      = Context.Get<FStringView>(TEXT("-CredentialsFileKeyName"),			Ret.CredentialsFileKeyName);
	Ret.AccessKey                   = Context.Get<FStringView>(TEXT("-AccessKey"),						Ret.AccessKey);
	Ret.MaxConcurrentDownloads		= Context.Get<int32>(TEXT("-MaxConcurrentDownloads"),				Ret.MaxConcurrentDownloads);
	Ret.RequestRangeSize			= Context.Get<int32>(TEXT("-RequestRangeSize"),						Ret.RequestRangeSize);

	return Ret;
}

static TArray<UE::IoStore::Serialization::V2::FOnDemandTocReader> GetTocFiles(const FString& Path)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V2;

	TArray<FString> TocFilePaths;
	if (IFileManager::Get().FileExists(*Path))
	{
		TocFilePaths.Add(Path);
	}
	else
	{
		TArray<FString> Filenames;
		IFileManager::Get().FindFiles(Filenames, *Path, FOnDemandFileExt::Toc);
		for (const FString& Filename : Filenames)
		{
			TocFilePaths.Add(Path / Filename);
		}
	}

	TArray<FOnDemandTocReader>  TocReaders;
	for (const FString& TocPath : TocFilePaths)
	{
		TIoStatusOr<FOnDemandTocReader> Reader = FOnDemandTocReader::Read(TocPath);
		if (Reader.IsOk())
		{
			UE_LOGF(LogIoStoreOnDemand, Display, "Loaded TOC file '%ls'", *TocPath);
			TocReaders.Add(Reader.ConsumeValueOrDie());
		}
		else
		{
			UE_LOGF(LogIoStoreOnDemand, Error, "Failed to read TOC file at '%ls', reason: '%ls'", *TocPath, *Reader.Status().ToString());
		}
	}

	return TocReaders;
}

static void PrimeContainer(const UE::IoStore::Serialization::V2::FOnDemandTocReader& TocReader, FS3Client& Client, const FPrimeParams& Params, FTransferQueue& Queue)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V2;

	TStringBuilder<128> Sb;
	FStringView ChunksDirectory;

	FPathViews::Append(Sb, FString(TocReader.ChunksDirectory()));
	FPathViews::Append(Sb, TEXT("chunks"));

	ChunksDirectory = Sb;
	if (ChunksDirectory.StartsWith('/'))
	{
		ChunksDirectory.RemovePrefix(1);
	}
	if (ChunksDirectory.EndsWith('/'))
	{
		ChunksDirectory.RemoveSuffix(1);
	}

	for (const FOnDemandContainerEntry& ContainerEntry : TocReader.Containers())
	{
		FOnDemandTocStorage Storage;
		TIoStatusOr<FOnDemandContainerTocView> ContainerResult = TocReader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);
		if (!ContainerResult.IsOk())
		{
			UE_LOGF(LogIoStoreOnDemand, Error, "Failed to read container '%s'", TocReader.GetString(ContainerEntry.ContainerName).GetData());
			continue;
		}

		FOnDemandContainerTocView Container = ContainerResult.ConsumeValueOrDie();

		for (const FOnDemandPartitionEntry& PartitionEntry : Container.PartitionEntries)
		{
			const FString Hash = LexToString(PartitionEntry.Hash);

			TStringBuilder<256> Key;
			Key << ChunksDirectory
				<< TEXT("/") << Hash.Left(2)
				<< TEXT("/") << Hash
				<< UE::IoStore::Serialization::FOnDemandFileExt::Partition;

			Queue.Enqueue(Key);
		}
	}
}

TIoStatusOr<FPrimeResult> PrimeCdn(const FPrimeParams& Params)
{
	FPrimeResult Result = { .Success = false };

	FS3ClientConfig ClientConfig;
	ClientConfig.ServiceUrl = Params.ServiceUrl;

	TArray<UE::IoStore::Serialization::V2::FOnDemandTocReader> TocReaders = GetTocFiles(Params.TocPath);
	if (TocReaders.IsEmpty())
	{
		UE_LOGF(LogIoStoreOnDemand, Error, "Failed to find container TOC files under '%ls'", *Params.TocPath);
		return FIoStatus(EIoErrorCode::FileNotOpen, TEXT("Failed to find the on demand TOC file"));
	}

	FS3ClientCredentials Credentials;
	if (!Params.CredentialsFile.IsEmpty())
	{
		UE_LOGF(LogIoStoreOnDemand, Display, "Loading credentials file '%ls'", *Params.CredentialsFile);
		FS3CredentialsProfileStore CredentialsStore = FS3CredentialsProfileStore::FromFile(Params.CredentialsFile);
		if (!CredentialsStore.TryGetCredentials(Params.CredentialsFileKeyName, Credentials))
		{
			return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Failed to find valid credentials in the credentials file"));
		}
		else
		{
			UE_LOGF(LogIoStoreOnDemand, Display, "Found credentials for '%ls'", *Params.CredentialsFileKeyName);
		}
	}
	else if (!Params.AccessKey.IsEmpty())
	{
		Credentials = FS3ClientCredentials(Params.AccessKey, Params.SecretKey, Params.SessionToken);
	}

	FS3Client Client(ClientConfig, Credentials);

	auto DownloadCallback = [RequestRangeSize = Params.RequestRangeSize](FS3Client& InClient, const FString& Bucket, const FTransferQueue::FQueueEntry& Entry) -> bool
	{
		FS3GetObjectResponse Response = InClient.GetObjectRange(FS3GetObjectRequest{ TEXT(""), Entry.Key }, 0, RequestRangeSize);
		if (!Response.IsOk())
		{
			TStringBuilder<256> ResponseErrorMsg;
			Response.GetErrorResponse(ResponseErrorMsg);
			UE_LOGF(LogIoStoreOnDemand, Warning, "Failed to fetch partition '%ls', reason: %ls", *Entry.Key, ResponseErrorMsg.ToString());
			return false;
		}

		return true;
	};

	FTransferQueue PrimeQueue(Client, TEXT(""), Params.MaxConcurrentDownloads, DownloadCallback);

	for (auto& Reader : TocReaders)
	{
		PrimeContainer(Reader, Client, Params, PrimeQueue);

		if (!PrimeQueue.Flush())
		{
			return FIoStatus(EIoErrorCode::WriteError, TEXT("Failed to download chunks"));
		}
	}

	return Result;
}

static int32 PrimeCdnCommandEntry(const FContext& Context)
{
	FSslModule::Get();

	FPrimeParams Params = BuildPrimeParams(Context);

	TIoStatusOr<FPrimeResult> Result = PrimeCdn(Params);

	return 0;
}

extern FArgumentSet S3Arguments;

static FCommand PrimeCdnCommand(
	PrimeCdnCommandEntry,
	TEXT("PrimeCdn"),
	TEXT("Used to prime CDN cache"),
	{
		TArgument<FStringView>(TEXT("TocPath"),					TEXT("Path of the uondemandtoc files/directory to prime with")),
		TArgument<FStringView>(TEXT("-ServiceUrl"),				TEXT("URL to the S3 instance to upload to")),
		TArgument<int32>(TEXT("-MaxConcurrentDownloads"),		TEXT("Number of downloads to run concurrently")),
		TArgument<int32>(TEXT("-RequestRangeSize"),				TEXT("Size of a HTTP GET request range")),
		S3Arguments
	}
);

} // namespace UE::IoStore::Tool