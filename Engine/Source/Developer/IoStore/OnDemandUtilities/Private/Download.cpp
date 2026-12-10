// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Command.h"
#include "Common.h"

#include "Algo/BinarySearch.h"
#include "Containers/LruCache.h"
#include "HAL/FileManager.h"
#include "IO/IoStore.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Memory/SharedBuffer.h"
#include "Misc/KeyChainUtilities.h"
#include "Misc/Paths.h"
#include "S3/S3Client.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryReader.h"

namespace UE::IoStore::Tool
{

////////////////////////////////////////////////////////////////////////////////
struct FDownloadParams
{
	FString ServiceUrl;
	FString Bucket;
	FString BucketPrefix;
	FString Region; 
	FString AccessKey;
	FString SecretKey;
	FString SessionToken;
	FString CredentialsFile;
	FString CredentialsFileKeyName;
	int32 MaxCacheCount = 128;
	FKeyChain KeyChain;

	static TIoStatusOr<FDownloadParams> Parse(const TCHAR* CommandLine);
	FIoStatus Validate() const;
};

FIoStatus FDownloadParams::Validate() const
{
	if (!AccessKey.IsEmpty() && SecretKey.IsEmpty())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Invalid secret key"));
	}
	else if (AccessKey.IsEmpty() && !SecretKey.IsEmpty())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Invalid access key"));
	}

	if (!CredentialsFile.IsEmpty() && CredentialsFileKeyName.IsEmpty())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Invalid credential file key name"));
	}

	if (ServiceUrl.IsEmpty() && Region.IsEmpty())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Service URL or AWS region needs to be specified"));
	}

	return FIoStatus::Ok;
}

////////////////////////////////////////////////////////////////////////////////
FIoStatus DownloadContainerFiles(const FDownloadParams& DownloadParams, const TArray<FString>& ContainerPaths)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V2;

	struct FContainerStats
	{
		uint64 TocEntryCount = 0;
		uint64 TocRawSize = 0;
		uint64 RawSize = 0;
		uint64 CompressedSize = 0;
		EIoContainerFlags ContainerFlags = EIoContainerFlags::None;
		FName CompressionMethod;
	};
	TMap<FString, FContainerStats> ContainerSummary;

	if (ContainerPaths.IsEmpty())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("No on-demand containers found"));
	}

	const double StartTime = FPlatformTime::Seconds();

	FS3ClientConfig Config;
	Config.ServiceUrl = DownloadParams.ServiceUrl;
	Config.Region = DownloadParams.Region;
	
	FS3ClientCredentials Credentials;
	if (DownloadParams.CredentialsFile.IsEmpty() == false)
	{
		UE_LOGF(LogIas, Display, "Loading credentials file '%ls'", *DownloadParams.CredentialsFile);
		FS3CredentialsProfileStore CredentialsStore = FS3CredentialsProfileStore::FromFile(DownloadParams.CredentialsFile);
		if (CredentialsStore.TryGetCredentials(DownloadParams.CredentialsFileKeyName, Credentials) == false)
		{
			return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Failed to find valid credentials in credentials file"));
		}
		else
		{
			UE_LOGF(LogIas, Display, "Found credentials for '%ls'", *DownloadParams.CredentialsFileKeyName);
		}
	}
	else
	{
		Credentials = FS3ClientCredentials(DownloadParams.AccessKey, DownloadParams.SecretKey, DownloadParams.SessionToken);
	}

	FS3Client Client(Config, Credentials);

	for (const FString& ContainerPath : ContainerPaths)
	{
		TIoStatusOr<FOnDemandTocReader> MaybeReader = FOnDemandTocReader::Read(ContainerPath);
		if (MaybeReader.IsOk() == false)
		{
			return MaybeReader.Status();
		}

		FString ContainerDirectory	= FPaths::GetPath(ContainerPath);
		FOnDemandTocReader Reader	= MaybeReader.ConsumeValueOrDie();

		for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
		{
			FOnDemandTocStorage Storage;
			TIoStatusOr<FOnDemandContainerTocView> MaybeView = Reader.ReadContainer(
				ContainerEntry, Storage, EOnDemandTocReaderOptions::ReadAttachedChunks);

			if (MaybeView.IsOk() == false)
			{
				return MaybeView.Status();
			}

			FOnDemandContainerTocView ContainerToc = MaybeView.ConsumeValueOrDie();

			TStringBuilder<256> FileTocKey;
			if (DownloadParams.BucketPrefix.IsEmpty() == false)
			{
				FileTocKey << DownloadParams.BucketPrefix << TEXT("/");
			}
			FileTocKey << ContainerEntry.UTocHash << TEXT(".utoc");

			UE_LOGF(LogIas, Display, "Fetching '%ls/%ls/%ls'", *Client.GetConfig().ServiceUrl, *DownloadParams.Bucket, FileTocKey.ToString());
			FS3GetObjectResponse Response = Client.GetObject(FS3GetObjectRequest
			{
				DownloadParams.Bucket,
				FString(FileTocKey).ToLower()
			});

			if (Response.IsOk() == false)
			{
				return FIoStatus(EIoErrorCode::ReadError, TEXT("Failed to load container .utoc file"));
			}

			FString ContainerName			= FString(ContainerToc.Header.ContainerName());
			const FString UTocPath			= FString::Printf(TEXT("%s/%s.utoc"), *ContainerDirectory, *ContainerName);
			const FString UCasPath			= FPaths::ChangeExtension(UTocPath, TEXT(".ucas")); 
			FContainerStats& ContainerStats = ContainerSummary.FindOrAdd(ContainerName);
			ContainerStats.TocRawSize		= Response.GetBody().GetSize();

			if (TUniquePtr<FArchive> TocFile(IFileManager::Get().CreateFileWriter(*UTocPath)); TocFile.IsValid())
			{
				UE_LOGF(LogIas, Display, "Writing '%ls'", *UTocPath);
				TocFile->Serialize((void*)Response.GetBody().GetData(), Response.GetBody().GetSize());
			}
			else
			{
				return FIoStatus(EIoErrorCode::WriteError, TEXT("Failed to write container .utoc file"));
			}

			FIoStoreTocResource FileToc;
			if (FIoStatus Status = FIoStoreTocResource::Read(*UTocPath, EIoStoreTocReadOptions::ReadAll, FileToc); Status.IsOk() == false)
			{
				return Status;
			}

			if (FileToc.Header.HasEncryptedTocSections())
			{
				const FNamedAESKey* Key = DownloadParams.KeyChain.GetEncryptionKeys().Find(FileToc.Header.EncryptionKeyGuid);

				if (Key == nullptr)
				{
					return FIoStatusBuilder(EIoErrorCode::InvalidEncryptionKey)
						<< TEXT("Missing decryption key for the encrypted chunk IDs in '") << UTocPath << TEXT("', use -CryptoKeys");
				}

				FIoStatus Status = FileToc.DecryptSections(Key->Key);

				if (!Status.IsOk())
				{
					return Status;
				}
			}

			const int32 TocEntryCount			= int32(FileToc.Header.TocEntryCount);
			const uint64 CompressionBlockSize	= FileToc.Header.CompressionBlockSize;
			ContainerStats.TocEntryCount		= TocEntryCount;
			ContainerStats.ContainerFlags		= FileToc.Header.ContainerFlags;

			TArray<int32> SortedIndices;
			for (int32 Idx = 0; Idx < TocEntryCount; ++Idx)
			{
				SortedIndices.Add(Idx);
			}

			Algo::Sort(SortedIndices, [&FileToc](int32 Lhs, int32 Rhs)
			{
				return FileToc.ChunkOffsetLengths[Lhs].GetOffset() < FileToc.ChunkOffsetLengths[Rhs].GetOffset();
			});

			FString ChunksRelativePath = DownloadParams.BucketPrefix.IsEmpty()
				? TEXT("chunks")
				: FString::Printf(TEXT("%s/chunks"), *FString(DownloadParams.BucketPrefix));
			ChunksRelativePath.ToLowerInline();

			TUniquePtr<FArchive> CasFile(IFileManager::Get().CreateFileWriter(*UCasPath));
			if (CasFile.IsValid() == false)
			{
				return FIoStatus(EIoErrorCode::WriteError, TEXT("Failed to write container .ucas file"));
			}
			TArray<uint8> PaddingBuffer;
			TLruCache<FIoHash, FSharedBuffer> PartitionCache(FMath::Clamp(DownloadParams.MaxCacheCount, 16, 512));

			for (int32 Idx = 0; Idx < TocEntryCount; ++Idx)
			{
				const int32 SortedIdx								= SortedIndices[Idx];
				const FIoChunkId& ChunkId							= FileToc.ChunkIds[SortedIdx];
				const FIoOffsetAndLength& OffsetLength				= FileToc.ChunkOffsetLengths[SortedIdx];
				const int32 FirstBlockIndex							= int32(OffsetLength.GetOffset() / CompressionBlockSize);
				const int32 LastBlockIndex							= int32((Align(OffsetLength.GetOffset() + OffsetLength.GetLength(), CompressionBlockSize) - 1) / CompressionBlockSize);
				const FIoStoreTocCompressedBlockEntry& FirstBlock	= FileToc.CompressionBlocks[FirstBlockIndex];
				const FName CompressionMethod						= FileToc.CompressionMethods[FirstBlock.GetCompressionMethodIndex()];

				if (CompressionMethod.IsNone() == false && ContainerStats.CompressionMethod.IsNone())
				{
					ContainerStats.CompressionMethod = CompressionMethod;
				}

				const int32 EntryIndex = Algo::LowerBound(ContainerToc.ChunkIds, ChunkId);
				if (EntryIndex >= ContainerToc.ChunkIds.Num() || ContainerToc.ChunkIds[EntryIndex] != ChunkId)
				{
					return FIoStatus(EIoErrorCode::UnknownChunkID, TEXT("Chunk id not found in on-demand container TOC"));
				}

				const FOnDemandChunkEntry& ChunkEntry			= ContainerToc.ChunkEntries[EntryIndex];
				const FOnDemandPartitionEntry& PartitionEntry	= ContainerToc.PartitionEntries[ChunkEntry.PartitionIndex];
				ContainerStats.RawSize							+= ChunkEntry.RawSize;

				// Attached chunks are read from the TOC, their partitions are not uploaded
				const int32 AttachedIndex = Algo::BinarySearchBy(ContainerToc.AttachedChunkEntries, ChunkId, &FOnDemandAttachedChunkEntry::ChunkId);

				FSharedBuffer PartitionChunk;
				if (AttachedIndex != INDEX_NONE)
				{
					const FOnDemandAttachedChunkEntry& Attached = ContainerToc.AttachedChunkEntries[AttachedIndex];
					const FMemoryView AttachedChunk = ContainerToc.AttachedChunks.Mid(Attached.Offset, Attached.Size);
					if (AttachedChunk.GetSize() != ChunkEntry.EncodedSize)
					{
						return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Attached chunk doesn't match its chunk entry"));
					}

					// The same bytes as the chunk's partition, which holds this chunk alone
					PartitionChunk = FSharedBuffer::Clone(AttachedChunk);
				}
				else if (FSharedBuffer* Cached = PartitionCache.FindAndTouch(PartitionEntry.Hash))
				{
					PartitionChunk = *Cached;
				}
				else
				{
					const FString HashString = LexToString(PartitionEntry.Hash);
					TStringBuilder<256> ChunkKey;
					ChunkKey << ChunksRelativePath
						<< TEXT("/") << HashString.Left(2)
						<< TEXT("/") << HashString
						<< UE::IoStore::Serialization::FOnDemandFileExt::Partition;

					UE_LOGF(LogIas, Display, "Fetching '%ls/%ls/%ls'", *Client.GetConfig().ServiceUrl, *DownloadParams.Bucket, ChunkKey.ToString());
					FS3GetObjectResponse ChunkResponse = Client.GetObject(FS3GetObjectRequest
					{
						DownloadParams.Bucket,
						FString(ChunkKey).ToLower()
					});

					if (ChunkResponse.IsOk() == false)
					{
						return FIoStatus(EIoErrorCode::ReadError, TEXT("Failed to fetch chunk"));
					}

					PartitionChunk = ChunkResponse.GetBody();
					PartitionCache.Add(PartitionEntry.Hash, PartitionChunk);
				}

				const uint64 Padding = FirstBlock.GetOffset() - CasFile->Tell();
				if (Padding > PaddingBuffer.Num())
				{
					PaddingBuffer.SetNumZeroed(int32(Padding));
				}

				if (Padding > 0)
				{
					CasFile->Serialize(PaddingBuffer.GetData(), Padding);
				}

				const uint64 ChunkOffset = AttachedIndex != INDEX_NONE ? 0 : ChunkEntry.PartitionOffset;
				FMemoryView Chunk = PartitionChunk.GetView().Mid(ChunkOffset, ChunkEntry.GetDiskSize());
				UE_LOGF(LogIas, Display, "Serializing chunk %d/%d ChunkId='%ls' (%llu B)",
					Idx + 1, TocEntryCount, *LexToString(ChunkId), Chunk.GetSize());

				check(CasFile->Tell() == FirstBlock.GetOffset());
				CasFile->Serialize((void*)Chunk.GetData(), Chunk.GetSize());
			}

			ContainerStats.CompressedSize = CasFile->Tell();
		}
	}

	{
		const double Duration = FPlatformTime::Seconds() - StartTime;

		UE_LOGF(LogIas, Display, "");
		UE_LOGF(LogIas, Display, "---------------------------------------- Download Summary --------------------------------------");
		UE_LOGF(LogIas, Display, "%-40ls: %ls", TEXT("Service URL"), *DownloadParams.ServiceUrl);
		UE_LOGF(LogIas, Display, "%-40ls: %ls", TEXT("Bucket"), *DownloadParams.Bucket);
		UE_LOGF(LogIas, Display, "%-40ls: %.2lf second(s)", TEXT("Duration"), Duration);
		UE_LOGF(LogIas, Display, "");

		UE_LOGF(LogIas, Display, "%-30ls %10ls %15ls %15ls %15ls %25ls",
			TEXT("Container"), TEXT("Flags"), TEXT("TOC Size (KB)"), TEXT("TOC Entries"), TEXT("Size (MB)"), TEXT("Compressed (MB)"));
		UE_LOGF(LogIas, Display, "-------------------------------------------------------------------------------------------------------------------------");
		
		FContainerStats TotalStats;
		for (const TTuple<FString, FContainerStats>& Kv : ContainerSummary)
		{
			const FString& ContainerName = Kv.Key;
			const FContainerStats& Stats = Kv.Value;

			FString CompressionInfo = "-";

			if (Stats.CompressionMethod != NAME_None)
			{
				const double Percentage = Stats.RawSize > 0 ? (double(Stats.RawSize - Stats.CompressedSize) / double(Stats.RawSize)) * 100.0 : 0.0;
				CompressionInfo = FString::Printf(TEXT("%.2lf (%.2lf%% %s)"),
					(double)Stats.CompressedSize / 1024.0 / 1024.0,
					Percentage,
					*Stats.CompressionMethod.ToString());
			}

			FString ContainerSettings = FString::Printf(TEXT("%s/%s/%s/%s/%s"),
				EnumHasAnyFlags(Stats.ContainerFlags, EIoContainerFlags::Compressed) ? TEXT("C") : TEXT("-"),
				EnumHasAnyFlags(Stats.ContainerFlags, EIoContainerFlags::Encrypted) ? TEXT("E") : TEXT("-"),
				EnumHasAnyFlags(Stats.ContainerFlags, EIoContainerFlags::Signed) ? TEXT("S") : TEXT("-"),
				EnumHasAnyFlags(Stats.ContainerFlags, EIoContainerFlags::Indexed) ? TEXT("I") : TEXT("-"),
				EnumHasAnyFlags(Stats.ContainerFlags, EIoContainerFlags::OnDemand) ? TEXT("O") : TEXT("-"));

			UE_LOGF(LogIas, Display, "%-30ls %10ls %15.2lf %15llu %15.2lf %25ls",
				*ContainerName,
				*ContainerSettings,
				(double)Stats.TocRawSize / 1024.0,
				Stats.TocEntryCount,
				(double)Stats.RawSize / 1024.0 / 1024.0,
				*CompressionInfo);

			TotalStats.TocEntryCount += Stats.TocEntryCount;
			TotalStats.TocRawSize += Stats.TocRawSize;
			TotalStats.RawSize += Stats.RawSize;
			TotalStats.CompressedSize += Stats.CompressedSize;
		}
		UE_LOGF(LogIas, Display, "-------------------------------------------------------------------------------------------------------------------------");
		UE_LOGF(LogIas, Display, "%-30ls %10ls %15.2lf %15llu %15.2lf %25.2lf ",
			TEXT("Total"),
			TEXT(""),
			(double)TotalStats.TocRawSize / 1024.0,
			TotalStats.TocEntryCount,
			(double)TotalStats.RawSize / 1024.0 / 1024.0,
			(double)TotalStats.CompressedSize / 1024.0 / 1024.0);

		UE_LOGF(LogIas, Display, "");
		UE_LOGF(LogIas, Display, "** Flags: (C)ompressed / (E)ncrypted / (S)igned) / (I)ndexed) / (O)nDemand **");
		UE_LOGF(LogIas, Display, "");
	}

	return FIoStatus::Ok;
}

////////////////////////////////////////////////////////////////////////////////
static FDownloadParams BuildDownloadParams(const FContext& Context)
{
	FDownloadParams Ret;

	Ret.ServiceUrl				= Context.Get<FStringView>(TEXT("-ServiceUrl"),				Ret.ServiceUrl);
	Ret.Bucket					= Context.Get<FStringView>(TEXT("-Bucket"),					Ret.Bucket);
	Ret.BucketPrefix			= Context.Get<FStringView>(TEXT("-BucketPrefix"),			Ret.BucketPrefix);
	Ret.Region					= Context.Get<FStringView>(TEXT("-Region"),					Ret.Region);
	Ret.AccessKey				= Context.Get<FStringView>(TEXT("-AccessKey"),				Ret.AccessKey);
	Ret.SecretKey				= Context.Get<FStringView>(TEXT("-SecretKey"),				Ret.SecretKey);
	Ret.SessionToken			= Context.Get<FStringView>(TEXT("-SessionToken"),			Ret.SessionToken);
	Ret.CredentialsFile			= Context.Get<FStringView>(TEXT("-CredentialsFile"),		Ret.CredentialsFile);
	Ret.CredentialsFileKeyName	= Context.Get<FStringView>(TEXT("-CredentialsFileKeyName"),	Ret.CredentialsFileKeyName);
	Ret.MaxCacheCount			= Context.Get<int32>(TEXT("-MaxCacheCount"),				Ret.MaxCacheCount);
	Ret.KeyChain				= Common::LoadCryptoKeys(Context);

	if (FIoStatus Validation = Ret.Validate(); !Validation.IsOk())
	{
		FString Reason = Validation.ToString();
		Context.Abort(*Reason);
	}

	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
static TArray<FString> GlobOnDemandTocs(const FContext& Context)
{
	FString GlobPattern = FString(Context.Get<FStringView>(TEXT("ContainerGlob")));

	TArray<FString> Ret;

	if (IFileManager::Get().FileExists(*GlobPattern))
	{
		Ret.Add(GlobPattern);
	}
	else if (IFileManager::Get().DirectoryExists(*GlobPattern))
	{
		FString Directory = GlobPattern;
		FPaths::NormalizeDirectoryName(Directory);
		const FString Pattern = Directory / FString::Printf(TEXT("*%s"), UE::IoStore::Serialization::FOnDemandFileExt::Toc);

		TArray<FString> FoundContainerFiles;
		IFileManager::Get().FindFiles(FoundContainerFiles, *Pattern, true, false);

		for (const FString& Filename : FoundContainerFiles)
		{
			Ret.Emplace(Directory / Filename);
		}
	}
	else
	{
		FString Directory = FPaths::GetPath(*GlobPattern);
		FPaths::NormalizeDirectoryName(Directory);

		TArray<FString> FoundContainerFiles;
		IFileManager::Get().FindFiles(FoundContainerFiles, *GlobPattern, true, false);

		for (const FString& Filename : FoundContainerFiles)
		{
			Ret.Emplace(Directory / Filename);
		}
	}

	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
static int32 DownloadCommandEntry(const Tool::FContext& Context)
{
	TArray<FString> Containers	= GlobOnDemandTocs(Context);
	FDownloadParams Params		= BuildDownloadParams(Context);
	FIoStatus Status			= DownloadContainerFiles(Params, Containers);

	if (!Status.IsOk())
	{
		FString Reason = Status.ToString();
		Context.Abort(*Reason);
	}

	return 0;
}

////////////////////////////////////////////////////////////////////////////////
extern FArgumentSet S3Arguments;

static FCommand DownloadCommand(
	DownloadCommandEntry,
	TEXT("Download"),
	TEXT("Fetches the cloud-stored contents of a given on-demand TOC"),
	{
		TArgument<FStringView>(TEXT("ContainerGlob"),		TEXT("Path globbed to discover input containers")),
		TArgument<FStringView>(TEXT("-BucketPrefix"),		TEXT("Path to prefix to bucket objects")),
		TArgument<int32>(TEXT("-MaxCacheCount"),			TEXT("Max number of partitions to keep in the cache (clamped to [16, 512])")),
		TArgument<FStringView>(TEXT("-CryptoKeys"),			TEXT("JSON encryption key file, needed for containers with encrypted TOC sections")),
		S3Arguments
	}
);

} // namespace UE::IoStore::Tool
