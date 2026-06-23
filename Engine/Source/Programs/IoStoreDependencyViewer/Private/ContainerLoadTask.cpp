// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContainerLoadTask.h"

#include "AssetCollection.h"
#include "IoStoreDependencyViewer.h"
#include "IoStoreLoader.h"
#include "IoStoreReaderAdapter.h"
#include "IoStoreReaderZenBuild.h"

#include "HAL/PlatformProcess.h"
#include "IO/IoStore.h"
#include "IO/IoContainerHeader.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

namespace
{
	constexpr int32 DefaultInTaskHeaderRetries = 3;

	// Shared message used by both adapter-init paths so the warning text stays
	// in one place.
	const FString DecryptionKeyWarning =
		TEXT("Container is encrypted but no decryption key is available.\n")
		TEXT("If this is a cloud build, ensure crypto.json search paths are configured in Engine.ini:\n")
		TEXT("[IoStoreDependencyViewer]\n")
		TEXT("+CryptoJsonSearchPath=<path_template>\n")
		TEXT("See IoStoreDependencyViewer.ini.example for configuration details.");

	// Read the container header chunk, parse the body + soft-package-refs slot,
	// and feed the result through FAssetCollection::ProcessContainerHeader.
	// Retries up to MaxRetries times between attempts. The in-task path uses
	// a flat 1s sleep; the final-retry pass uses exponential backoff
	// (2s, 4s, 8s, 16s) so a flaky cloud has time to recover before each
	// successive retry burns. Returns true if the header was successfully read
	// and processed.
	bool ReadAndProcessHeader(
		FAssetCollection& Assets,
		const TSharedPtr<FIoStoreReaderAdapter>& Adapter,
		const TSharedPtr<FIoContainerMetaReader>& MetaReader,
		const FString& ContainerName,
		const FIoChunkId& ContainerHeaderChunkId,
		const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>& LocalChunkMap,
		int32 MaxRetries,
		bool bRetryPass)
	{
		for (int32 Retry = 0; Retry < MaxRetries; ++Retry)
		{
			if (Retry > 0)
			{
				const float SleepSeconds = bRetryPass
					? 2.0f * static_cast<float>(1 << (Retry - 1))  // 2,4,8,16,...
					: 1.0f;
				UE_LOGF(LogIoStoreDependencyViewer, Warning,
					"    %ls container header read for %ls (attempt %d/%d) after %.1fs sleep",
					bRetryPass ? TEXT("Final retry of") : TEXT("Retrying"),
					*ContainerName, Retry + 1, MaxRetries, SleepSeconds);
				FPlatformProcess::Sleep(SleepSeconds);
			}

			TIoStatusOr<FIoBuffer> HeaderBuffer = Adapter->Read(ContainerHeaderChunkId, FIoReadOptions());
			if (!HeaderBuffer.IsOk())
			{
				UE_LOGF(LogIoStoreDependencyViewer, Warning,
					"    Failed to read container header for %ls (attempt %d/%d): %ls",
					*ContainerName, Retry + 1, MaxRetries, *HeaderBuffer.Status().ToString());
				continue;
			}

			FIoContainerHeader Header;
			FMemoryReaderView HeaderReader(HeaderBuffer.ValueOrDie().GetView());
			HeaderReader << Header;

			if (!HeaderReader.IsError() && !HeaderReader.IsCriticalError() && Header.SoftPackageReferencesSerialInfo.Size > 0)
			{
				const int64 Offset64 = Header.SoftPackageReferencesSerialInfo.Offset;
				const int64 Size64 = Header.SoftPackageReferencesSerialInfo.Size;
				const int64 EndOffset = Offset64 + Size64;
				if (Offset64 >= 0 && Size64 > 0 && EndOffset >= Offset64 && EndOffset <= HeaderReader.TotalSize())
				{
					HeaderReader.Seek(Header.SoftPackageReferencesSerialInfo.Offset);
					HeaderReader << Header.SoftPackageReferences;

					if (!HeaderReader.IsError() && !HeaderReader.IsCriticalError())
					{
						UE_LOGF(LogIoStoreDependencyViewer, Display, "  Loaded soft package references: %d packages",
							Header.SoftPackageReferences.PackageIds.Num());
					}
				}
			}

			if (HeaderReader.IsError() || HeaderReader.IsCriticalError())
			{
				UE_LOGF(LogIoStoreDependencyViewer, Error, "    Failed to deserialize container header for %ls", *ContainerName);
				continue;
			}

			Assets.ProcessContainerHeader(Header, ContainerName, LocalChunkMap, MetaReader);
			if (bRetryPass)
			{
				UE_LOGF(LogIoStoreDependencyViewer, Display,
					"  Final retry succeeded for %ls: %d packages",
					*ContainerName, Header.PackageIds.Num());
			}
			else
			{
				UE_LOGF(LogIoStoreDependencyViewer, Display, "    Container header loaded: %d packages", Header.PackageIds.Num());
			}
			return true;
		}
		return false;
	}
} // namespace

FContainerLoadTask::FContainerLoadTask(
	FString InTocFile,
	FString InDirectoryPath,
	const TMap<FGuid, FAES::FAESKey>& InEncryptionKeys,
	const FContainerLoadCloudContext& InCloudContext)
	: TocFile(MoveTemp(InTocFile))
	, DirectoryPath(MoveTemp(InDirectoryPath))
	, EncryptionKeys(InEncryptionKeys)
	, CloudContext(InCloudContext)
{
	ContainerName = FPaths::GetBaseFilename(TocFile);
	DisplayContainerName = ContainerName + TEXT(".utoc");
}

bool FContainerLoadTask::Run(
	FAssetCollection& Assets,
	const TSharedPtr<FIoContainerMetaReader>& MetaReader,
	FString& OutErrorMessage,
	FString& OutWarningMessage)
{
	OutErrorMessage.Empty();
	OutWarningMessage.Empty();

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading container: %ls", *TocFile);

	FIoStoreTocResource TocResource;
	FIoStatus TocStatus = FIoStoreTocResource::Read(*TocFile, EIoStoreTocReadOptions::Default, TocResource);
	if (!TocStatus.IsOk())
	{
		OutErrorMessage = FString::Printf(TEXT("Failed to read TOC header: %s"), *TocStatus.ToString());
		UE_LOGF(LogIoStoreDependencyViewer, Error, "%ls - %ls", *ContainerName, *OutErrorMessage);
		return false;
	}

	const uint8 TocVersion = TocResource.Header.Version;
	const uint8 LatestVersion = static_cast<uint8>(EIoStoreTocVersion::Latest);
	if (TocVersion > LatestVersion)
	{
		OutErrorMessage = FString::Printf(
			TEXT("Incompatible IoStore version: Container version %d, Latest supported %d. ")
			TEXT("This file was created with a newer version of the engine."),
			TocVersion, LatestVersion);
		UE_LOGF(LogIoStoreDependencyViewer, Error, "%ls - %ls", *ContainerName, *OutErrorMessage);
		return false;
	}
	if (TocVersion < static_cast<uint8>(EIoStoreTocVersion::Initial))
	{
		OutErrorMessage = FString::Printf(TEXT("Invalid IoStore version: %d"), TocVersion);
		UE_LOGF(LogIoStoreDependencyViewer, Error, "%ls - %ls", *ContainerName, *OutErrorMessage);
		return false;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "  TOC Version: %d (Latest: %d)", TocVersion, LatestVersion);

	const FString ContainerPath = FPaths::ChangeExtension(TocFile, TEXT(""));

	if (CloudContext.bUsePartialDownloads && !CloudContext.ZenExePath.IsEmpty())
	{
		const FString PartCacheDir = FPaths::Combine(DirectoryPath, TEXT("PartCache"), ContainerName);
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  Using partial downloads (zen build reader)");
		UE_LOGF(LogIoStoreDependencyViewer, Display, "  PartCache: %ls", *PartCacheDir);

		TUniquePtr<FIoStoreReaderZenBuild> ZenReader = MakeUnique<FIoStoreReaderZenBuild>();
		FIoStatus Status = ZenReader->Initialize(
			ContainerPath,
			EncryptionKeys,
			CloudContext.ZenExePath,
			CloudContext.OidcExePath,
			CloudContext.CloudNamespace,
			CloudContext.CloudBucket,
			CloudContext.CloudBuildId,
			CloudContext.CloudProxyUrl,
			CloudContext.BaseDownloadDirectory,
			PartCacheDir);

		if (!Status.IsOk())
		{
			if (Status.ToString().Contains(TEXT("Missing decryption key")))
			{
				OutWarningMessage = DecryptionKeyWarning;
				UE_LOGF(LogIoStoreDependencyViewer, Warning, "%ls - %ls", *ContainerName, *OutWarningMessage);
			}
			else
			{
				OutErrorMessage = FString::Printf(TEXT("Failed to initialize zen build reader: %s"), *Status.ToString());
				UE_LOGF(LogIoStoreDependencyViewer, Warning, "%ls - %ls", *ContainerName, *OutErrorMessage);
			}
			return false;
		}

		Adapter = MakeShared<FIoStoreReaderAdapter>(MoveTemp(ZenReader));
	}
	else
	{
		TUniquePtr<FIoStoreReader> StandardReader = MakeUnique<FIoStoreReader>();
		FIoStatus Status = StandardReader->Initialize(*ContainerPath, EncryptionKeys);

		if (!Status.IsOk())
		{
			if (Status.ToString().Contains(TEXT("Missing decryption key")))
			{
				OutWarningMessage = DecryptionKeyWarning;
				UE_LOGF(LogIoStoreDependencyViewer, Warning, "%ls - %ls", *ContainerName, *OutWarningMessage);
			}
			else
			{
				OutErrorMessage = FString::Printf(TEXT("Failed to load container: %s"), *Status.ToString());
				UE_LOGF(LogIoStoreDependencyViewer, Warning, "%ls - %ls", *ContainerName, *OutErrorMessage);
			}
			return false;
		}

		Adapter = MakeShared<FIoStoreReaderAdapter>(MoveTemp(StandardReader));
	}

	const int32 ChunkCount = Adapter->GetChunkCount();
	UE_LOGF(LogIoStoreDependencyViewer, Display, "Container: %ls, Chunks: %d", *ContainerName, ChunkCount);

	// Build the per-container asset list off-lock, then publish in one batch.
	// Avoids ~ChunkCount global-lock round trips per container (a major cause
	// of long-tail stalls when a single huge container's enumerate is the only
	// remaining work — e.g. pakchunk11 / pakchunk30 with 300K+ chunks).
	TArray<TSharedPtr<FIoStoreAssetInfo>> LocalAssets;
	LocalAssets.Reserve(ChunkCount);

	FString CapturedDisplayName = DisplayContainerName;
	Adapter->EnumerateChunks([&LocalAssets, &CapturedDisplayName](FIoStoreTocChunkInfo&& ChunkInfo)
	{
		TSharedPtr<FIoStoreAssetInfo> Asset = MakeShared<FIoStoreAssetInfo>();
		Asset->ChunkId = ChunkInfo.Id;
		Asset->ContainerName = CapturedDisplayName;
		Asset->Size = ChunkInfo.Size;
		Asset->CompressedSize = ChunkInfo.CompressedSize;
		Asset->bIsCompressed = ChunkInfo.bIsCompressed;
		Asset->PartitionIndex = ChunkInfo.PartitionIndex;

		Asset->FileName = ChunkInfo.FileName;
		if (Asset->FileName.IsEmpty())
		{
			Asset->FileName = FString::Printf(TEXT("Chunk_%s"), *LexToString(ChunkInfo.Id));
		}

		LocalAssets.Add(MoveTemp(Asset));
		return true;
	});

	// Per-container chunkId map. Built before publish so ProcessContainerHeader
	// (below) attributes deps to this container's assets and is also stashed on
	// the collection for the inclusive-size walk.
	LocalChunkMap.Reserve(LocalAssets.Num());
	for (const TSharedPtr<FIoStoreAssetInfo>& Asset : LocalAssets)
	{
		LocalChunkMap.Add(Asset->ChunkId, Asset);
	}

	Assets.RegisterContainerAssets(DisplayContainerName, MoveTemp(LocalAssets), LocalChunkMap);

	ContainerHeaderChunkId = CreateIoChunkId(Adapter->GetContainerId().Value(), 0, EIoChunkType::ContainerHeader);

	return ReadAndProcessHeader(Assets, Adapter, MetaReader, ContainerName, ContainerHeaderChunkId, LocalChunkMap, DefaultInTaskHeaderRetries, /*bRetryPass=*/false);
}

bool FContainerLoadTask::RetryHeaderRead(
	FAssetCollection& Assets,
	const TSharedPtr<FIoContainerMetaReader>& MetaReader,
	int32 MaxRetries)
{
	if (!Adapter.IsValid())
	{
		return false;
	}
	return ReadAndProcessHeader(Assets, Adapter, MetaReader, ContainerName, ContainerHeaderChunkId, LocalChunkMap, MaxRetries, /*bRetryPass=*/true);
}
