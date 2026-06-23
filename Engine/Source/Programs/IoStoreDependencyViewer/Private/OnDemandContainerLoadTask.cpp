// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnDemandContainerLoadTask.h"

#include "AssetCollection.h"
#include "IoStoreDependencyViewer.h"

FOnDemandContainerLoadTask::FOnDemandContainerLoadTask(
	FString InContainerName,
	FString InDirectoryPath,
	const FContainerLoadCloudContext& InCloudContext)
	: ContainerName(MoveTemp(InContainerName))
	, DirectoryPath(MoveTemp(InDirectoryPath))
	, CloudContext(InCloudContext)
{
	// Display name carries the source extension so the GUI / JSON / clipboard
	// can tell .uondemandtoc containers apart from .utoc ones with the same
	// base name.
	DisplayContainerName = ContainerName + TEXT(".uondemandtoc");
}

FIoBuffer FOnDemandContainerLoadTask::FetchHeaderViaSiblingZen(const FIoChunkId& ContainerHeaderChunkId) const
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	if (!CloudContext.bUsePartialDownloads || CloudContext.ZenExePath.IsEmpty())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning,
			"    %ls: No embedded header and partial downloads not configured (bUsePartialDownloads=%d, ZenExePath='%ls'). Container header SKIPPED.",
			*ContainerName, (int32)CloudContext.bUsePartialDownloads, *CloudContext.ZenExePath);
		return FIoBuffer();
	}

	const FString ContainerTocPath = FPaths::Combine(DirectoryPath, ContainerName + TEXT(".utoc"));
	if (!PlatformFile.FileExists(*ContainerTocPath))
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning,
			"    %ls: No .utoc file found at '%ls'. Cannot fetch container header via zen.",
			*ContainerName, *ContainerTocPath);
		return FIoBuffer();
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "    Fetching container header chunk from zen for %ls", *ContainerName);

	const FString ContainerPath = FPaths::ChangeExtension(ContainerTocPath, TEXT(""));
	const FString TempPartCacheDir = FPaths::Combine(DirectoryPath, TEXT("PartCache"), ContainerName);

	TUniquePtr<FIoStoreReaderZenBuild> TempZenReader = MakeUnique<FIoStoreReaderZenBuild>();
	FIoStatus TempStatus = TempZenReader->Initialize(
		ContainerPath,
		TMap<FGuid, FAES::FAESKey>(),
		CloudContext.ZenExePath,
		CloudContext.OidcExePath,
		CloudContext.CloudNamespace,
		CloudContext.CloudBucket,
		CloudContext.CloudBuildId,
		CloudContext.CloudProxyUrl,
		CloudContext.BaseDownloadDirectory,
		TempPartCacheDir);

	if (!TempStatus.IsOk())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error,
			"    %ls: Zen reader initialization FAILED: %ls", *ContainerName, *TempStatus.ToString());
		return FIoBuffer();
	}

	constexpr int32 MaxZenRetries = 3;
	for (int32 Retry = 0; Retry < MaxZenRetries; ++Retry)
	{
		if (Retry > 0)
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "    %ls: Retrying zen container header fetch (attempt %d/%d)",
				*ContainerName, Retry + 1, MaxZenRetries);
			FPlatformProcess::Sleep(1.0f);
		}

		TIoStatusOr<FIoBuffer> HeaderBuffer = TempZenReader->Read(ContainerHeaderChunkId, FIoReadOptions());
		if (HeaderBuffer.IsOk())
		{
			FIoBuffer Out = HeaderBuffer.ConsumeValueOrDie();
			UE_LOGF(LogIoStoreDependencyViewer, Display, "    %ls: Successfully fetched container header via zen (%llu bytes)",
				*ContainerName, Out.GetSize());
			return Out;
		}

		if (Retry == MaxZenRetries - 1)
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "    %ls: FAILED to fetch container header via zen after %d attempts: %ls",
				*ContainerName, MaxZenRetries, *HeaderBuffer.Status().ToString());
		}
		else
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "    %ls: Zen fetch attempt %d failed: %ls",
				*ContainerName, Retry + 1, *HeaderBuffer.Status().ToString());
		}
	}

	return FIoBuffer();
}

void FOnDemandContainerLoadTask::DeserializeAndProcessHeader(
	const FIoBuffer& ContainerHeaderData,
	FAssetCollection& Assets,
	const TSharedPtr<FIoContainerMetaReader>& MetaReader)
{
	FLargeMemoryReader Ar(
		ContainerHeaderData.GetData(),
		ContainerHeaderData.GetSize());

	FIoContainerHeader ContainerHeader;
	Ar << ContainerHeader;

	if (!Ar.IsError() && !Ar.IsCriticalError() && ContainerHeader.SoftPackageReferencesSerialInfo.Size > 0)
	{
		const int64 Offset64 = ContainerHeader.SoftPackageReferencesSerialInfo.Offset;
		const int64 Size64 = ContainerHeader.SoftPackageReferencesSerialInfo.Size;
		const int64 EndOffset = Offset64 + Size64;
		if (Offset64 >= 0 && Size64 > 0 && EndOffset >= Offset64 && EndOffset <= Ar.TotalSize())
		{
			Ar.Seek(ContainerHeader.SoftPackageReferencesSerialInfo.Offset);
			Ar << ContainerHeader.SoftPackageReferences;

			if (!Ar.IsError() && !Ar.IsCriticalError())
			{
				UE_LOGF(LogIoStoreDependencyViewer, Display, "    Loaded soft package references: %d packages",
					ContainerHeader.SoftPackageReferences.PackageIds.Num());
			}
		}
		else
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "    Invalid soft package reference offset or size");
		}
	}

	if (Ar.IsError() || Ar.IsCriticalError())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "    Failed to deserialize container header for %ls", *ContainerName);
		return;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "    Container header loaded: %d packages",
		ContainerHeader.PackageIds.Num());

	Assets.ProcessContainerHeader(ContainerHeader, ContainerName, LocalChunkMap, MetaReader);
}
