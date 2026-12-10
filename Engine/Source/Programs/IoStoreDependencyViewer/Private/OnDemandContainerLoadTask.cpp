// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnDemandContainerLoadTask.h"

#include "AssetCollection.h"
#include "IoStoreDependencyViewer.h"

FOnDemandContainerLoadTask::FOnDemandContainerLoadTask(
	FString InContainerName,
	FString InDirectoryPath,
	const TMap<FGuid, FAES::FAESKey>& InEncryptionKeys,
	const FContainerLoadCloudContext& InCloudContext)
	: ContainerName(MoveTemp(InContainerName))
	, DirectoryPath(MoveTemp(InDirectoryPath))
	, EncryptionKeys(InEncryptionKeys)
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
		EncryptionKeys,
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

	// Same reasoning as the .utoc path in ContainerLoadTask.cpp: operator<< consumes the version
	// without storing it, and both the store-entry stride and the meaning of an empty soft-dep
	// result depend on it.
	uint32 HeaderSignature = 0;
	uint32 HeaderVersion = 0;
	if (Ar.TotalSize() >= static_cast<int64>(sizeof(HeaderSignature) + sizeof(HeaderVersion)))
	{
		Ar << HeaderSignature;
		Ar << HeaderVersion;
		Ar.Seek(0);
	}

	if (HeaderSignature == FIoContainerHeader::Signature && HeaderVersion > static_cast<uint32>(EIoContainerHeaderVersion::Latest))
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error,
			"    Container header version %u for %ls is newer than the maximum this build supports (%u). "
			"Refusing to parse it: FFilePackageStoreEntry is read at the compiled-in stride, so a newer layout "
			"yields wrong dependencies rather than none. Rebuild IoStoreDependencyViewer from the branch that produced this build.",
			HeaderVersion, *ContainerName, static_cast<uint32>(EIoContainerHeaderVersion::Latest));
		return;
	}

	// Matches the .utoc path in ContainerLoadTask: without this, operator<< fails for anything below
	// NoExportInfo and the container is reported as having a corrupt header rather than an old one.
	if (HeaderSignature == FIoContainerHeader::Signature && HeaderVersion < static_cast<uint32>(EIoContainerHeaderVersion::NoExportInfo))
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error,
			"    Container header version %u for %ls is older than the minimum the engine can read (%u). "
			"Dependency data is unavailable for this container.",
			HeaderVersion, *ContainerName, static_cast<uint32>(EIoContainerHeaderVersion::NoExportInfo));
		return;
	}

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

	if (HeaderVersion < static_cast<uint32>(EIoContainerHeaderVersion::SoftPackageReferences))
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning,
			"    Container header version %u for %ls predates soft package references (%u); soft dependencies are unavailable for this container, not absent.",
			HeaderVersion, *ContainerName, static_cast<uint32>(EIoContainerHeaderVersion::SoftPackageReferences));
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "    Container header loaded: %d packages (container header version %u)",
		ContainerHeader.PackageIds.Num(), HeaderVersion);

	ResolveTagSets(ContainerHeader);

	Assets.ProcessContainerHeader(ContainerHeader, ContainerName, LocalChunkMap, MetaReader);
}

void FOnDemandContainerLoadTask::ResolveTagSets(const FIoContainerHeader& ContainerHeader)
{
	if (PendingTagSets.IsEmpty())
	{
		return;
	}

	const uint32 NumPackages = static_cast<uint32>(ContainerHeader.PackageIds.Num());
	int32 NumApplied = 0;
	int32 NumOutOfRange = 0;
	int32 NumUnmapped = 0;

	for (const TPair<FString, TArray<uint32>>& TagSet : PendingTagSets)
	{
		for (const uint32 PackageIndex : TagSet.Value)
		{
			if (PackageIndex >= NumPackages)
			{
				++NumOutOfRange;
				continue;
			}

			const FIoChunkId PackageChunkId = CreatePackageDataChunkId(ContainerHeader.PackageIds[PackageIndex]);
			if (TSharedPtr<FIoStoreAssetInfo>* Asset = LocalChunkMap.Find(PackageChunkId))
			{
				// AddUnique because neither producer enforces uniqueness: the tag-set JSON
				// may name a package twice under one tag (Upload.cpp LoadTagSets), and the
				// TOC format permits repeated tag names (OnDemandContainerToc.cpp AddTagSet).
				(*Asset)->Tags.AddUnique(TagSet.Key);
				++NumApplied;
			}
			else
			{
				++NumUnmapped;
			}
		}
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display,
		"    Resolved %d tag set(s): %d tag(s) applied, %d unmapped, %d out of range",
		PendingTagSets.Num(), NumApplied, NumUnmapped, NumOutOfRange);

	PendingTagSets.Empty();
}
