// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookMetadataFiles.h"

#include "AssetRegistry/AssetRegistryState.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CookMetadata.h"
#include "CookedPackageStore.h"
#include "HAL/FileManager.h"
#include "IO/IoBuffer.h"
#include "IO/IoStore.h"
#include "Memory/MemoryView.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Serialization/LargeMemoryReader.h"
#include "ZenStoreHttpClient.h"

// Returns the hash of the development asset registry or 0 on failure.
static uint64 LoadAssetRegistry(FCookedPackageStore* InPackageStore, const FString& InAssetRegistryFileName, FIoChunkId InAssetRegistryChunkId, FAssetRegistryState& OutAssetRegistry)
{
	FAssetRegistryVersion::Type Version;
	FAssetRegistryLoadOptions Options(UE::AssetRegistry::ESerializationTarget::ForDevelopment);

	if (InPackageStore && InPackageStore->HasZenStoreClient() && InAssetRegistryChunkId.IsValid())
	{
		TIoStatusOr<FIoBuffer> BufferStatus = InPackageStore->ReadChunk(InAssetRegistryChunkId);
		if (!BufferStatus.IsOk())
		{
			UE_LOGF(LogIoStore, Error, "Failed to read development asset registry '%ls' from Zen: %ls", *InAssetRegistryFileName, *BufferStatus.Status().ToString());
			return 0;
		}
		FIoBuffer Buffer = BufferStatus.ConsumeValueOrDie();
		uint64 DevArHash = UE::Cook::FCookMetadataState::ComputeHashOfDevelopmentAssetRegistry(Buffer.GetView());

		FLargeMemoryReader MemoryReader(Buffer.GetData(), Buffer.GetSize());
		if (OutAssetRegistry.Load(MemoryReader, Options, &Version))
		{
			return DevArHash;
		}
	}
	else
	{
		TUniquePtr<FArchive> FileReader(IFileManager::Get().CreateFileReader(*InAssetRegistryFileName));
		if (FileReader)
		{
			TArray64<uint8> Data;
			Data.SetNumUninitialized(FileReader->TotalSize());
			FileReader->Serialize(Data.GetData(), Data.Num());
			check(!FileReader->IsError());

			uint64 DevArHash = UE::Cook::FCookMetadataState::ComputeHashOfDevelopmentAssetRegistry(MakeMemoryView(Data));

			FLargeMemoryReader MemoryReader(Data.GetData(), Data.Num());
			if (OutAssetRegistry.Load(MemoryReader, Options, &Version))
			{
				return DevArHash;
			}
		}
	}

	return 0;
}

FString FindMetadataFilesDir(const FString& InCookedDir)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FindMetadataFilesDir);

	// Should be \\GameName\\Metadata, but we don't know what "GameName" is. Identify it by a directory named Metadata
	// with any of these files in it:
	//     CookedSettings.txt
	//     DevelopmentAssetRegistry.bin
	// CookedSettings.txt is always written by the cooker, but sometimes we create the Metadata folder synthetically
	// during builds and only copy the single file DevelopmentAssetRegistry.bin into it.
	TArray<FString> PossibleMetadataDirs;
	IFileManager::Get().FindFilesRecursive(PossibleMetadataDirs, *InCookedDir, TEXT("Metadata"), false, true);
	PossibleMetadataDirs.RemoveAll([](const FString& Dir)
		{
			return !IFileManager::Get().FileExists(*(Dir / TEXT("CookedSettings.txt")))
				&& !IFileManager::Get().FileExists(*(Dir / GetDevelopmentAssetRegistryFilename()));
		});

	if (PossibleMetadataDirs.Num() > 1)
	{
		UE_LOGF(LogIoStore, Warning, "Found multiple possible Metadata directories:");
		for (const FString& Dir : PossibleMetadataDirs)
		{
			UE_LOGF(LogIoStore, Warning, "    %ls", *Dir);
		}
	}

	if (PossibleMetadataDirs.Num() == 0)
	{
		return FString();
	}

	FPaths::NormalizeFilename(PossibleMetadataDirs[0]);
	return MoveTemp(PossibleMetadataDirs[0]);
}

/**
 * When the development asset registry is not on disk, look for it in the zenserver oplog under the project's
 * Metadata folder. Returns the asset registry filename and sets OutChunkId on success, or returns empty.
 */
static FString FindZenDevelopmentAssetRegistry(FCookedPackageStore& InPackageStore, const FString& InCookedDir,
	FIoChunkId& OutChunkId)
{
	UE::FZenStoreHttpClient* ZenStoreClient = InPackageStore.GetZenStoreClient();
	if (!ZenStoreClient)
	{
		return FString();
	}
	TIoStatusOr<FCbObject> ProjectInfoStatus = ZenStoreClient->GetProjectInfo().Get();
	if (!ProjectInfoStatus.IsOk())
	{
		return FString();
	}
	FCbObject ProjectInfo = ProjectInfoStatus.ConsumeValueOrDie();
	FString ProjectFile(ProjectInfo["projectfile"].AsString());
	FString ProjectName = FPaths::GetBaseFilename(ProjectFile);
	if (ProjectName.IsEmpty() && FPaths::IsProjectFilePathSet())
	{
		// A project created over a non-local connection records no project file.
		ProjectName = FPaths::GetBaseFilename(FPaths::GetProjectFilePath());
	}
	if (ProjectName.IsEmpty())
	{
		return FString();
	}

	FString CandidateAssetRegistryFilename = FPaths::Combine(InCookedDir, ProjectName, "Metadata", GetDevelopmentAssetRegistryFilename());
	FPaths::NormalizeFilename(CandidateAssetRegistryFilename);
	OutChunkId = InPackageStore.GetChunkIdFromFileName(CandidateAssetRegistryFilename);
	if (!OutChunkId.IsValid())
	{
		return FString();
	}
	return CandidateAssetRegistryFilename;
}

ECookMetadataFiles FindAndLoadMetadataFiles(
	FCookedPackageStore* InPackageStore,
	const FString& InCookedDir, ECookMetadataFiles InRequiredFiles,
	FAssetRegistryState& OutAssetRegistry, FString* OutAssetRegistryFileName /*optional, set on success*/,
	UE::Cook::FCookMetadataState* OutCookMetadata, FString* OutCookMetadataFileName /*optional, set on success or need*/)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(LoadingAssetRegistry);

	FString MetadataFilesDir = InPackageStore
		? InPackageStore->GetMetadataFilesDir()
		: FindMetadataFilesDir(InCookedDir);
	FString AssetRegistryFileName;
	FIoChunkId AssetRegistryChunkId = FIoChunkId::InvalidChunkId;
	if (!MetadataFilesDir.IsEmpty())
	{
		AssetRegistryFileName = MetadataFilesDir / GetDevelopmentAssetRegistryFilename();
		if (!IFileManager::Get().FileExists(*AssetRegistryFileName))
		{
			AssetRegistryFileName.Reset();
		}
	}
	if (AssetRegistryFileName.IsEmpty() && InPackageStore)
	{
		AssetRegistryFileName = FindZenDevelopmentAssetRegistry(*InPackageStore, InCookedDir, AssetRegistryChunkId);
		if (!AssetRegistryFileName.IsEmpty())
		{
			MetadataFilesDir = FPaths::GetPath(AssetRegistryFileName);
		}
	}
	if (AssetRegistryFileName.IsEmpty())
	{
		if (EnumHasAnyFlags(InRequiredFiles, ECookMetadataFiles::AssetRegistry))
		{
			UE_LOGF(LogIoStore, Error, "No development asset registry file found!");
		}
		else
		{
			UE_LOGF(LogIoStore, Display, "No development asset registry file found!");
		}
		return ECookMetadataFiles::None;
	}

	UE_LOGF(LogIoStore, Display, "Using input asset registry: %ls", *AssetRegistryFileName);
	uint64 LoadedDevArHash = LoadAssetRegistry(InPackageStore, AssetRegistryFileName, AssetRegistryChunkId, OutAssetRegistry);

	if (LoadedDevArHash == 0)
	{
		return ECookMetadataFiles::None; // already logged
	}

	// If we found the asset registry, try and find the cook metadata that should be next to it.
	ECookMetadataFiles ResultFiles = ECookMetadataFiles::AssetRegistry;

	if (OutCookMetadata)
	{
		// The cook metadata file should be adjacent to the development asset registry.
		FString CookMetadataFileName = MetadataFilesDir / UE::Cook::GetCookMetadataFilename();

		auto ValidateAndOutputCookMetadata = [InRequiredFiles, LoadedDevArHash, &CookMetadataFileName, &OutCookMetadata, &OutCookMetadataFileName, &ResultFiles]()
		{

			if (OutCookMetadata->GetAssociatedDevelopmentAssetRegistryHash() != LoadedDevArHash &&
				OutCookMetadata->GetAssociatedDevelopmentAssetRegistryHashPostWriteback() != LoadedDevArHash) // during testing we can repeat stage after cook so we might have already edited it.
			{
				if (EnumHasAnyFlags(InRequiredFiles, ECookMetadataFiles::CookMetadata))
				{
					UE_LOGF(LogIoStore, Error,
						"Cook metadata file mismatch: Hash of associated development asset registry does not match. [%ls] %llx vs %llx (%llx post writeback)",
						*CookMetadataFileName, LoadedDevArHash, OutCookMetadata->GetAssociatedDevelopmentAssetRegistryHash(), OutCookMetadata->GetAssociatedDevelopmentAssetRegistryHashPostWriteback());
					return false;
				}
				else
				{
					UE_LOGF(LogIoStore, Display,
						"Cook metadata file mismatch: Hash of associated development asset registry does not match. [%ls] %llx vs %llx (%llx post writeback)",
						*CookMetadataFileName, LoadedDevArHash, OutCookMetadata->GetAssociatedDevelopmentAssetRegistryHash(), OutCookMetadata->GetAssociatedDevelopmentAssetRegistryHashPostWriteback());
					OutCookMetadata->Reset();
				}
			}
			else
			{
				EnumAddFlags(ResultFiles, ECookMetadataFiles::CookMetadata);
				if (OutCookMetadataFileName)
				{
					*OutCookMetadataFileName = MoveTemp(CookMetadataFileName);
				}
			}
			return true;
		};

		FIoChunkId CookMetadataChunkId = FIoChunkId::InvalidChunkId;
		if (InPackageStore && InPackageStore->HasZenStoreClient())
		{
			CookMetadataChunkId = InPackageStore->GetChunkIdFromFileName(CookMetadataFileName);
		}

		if (IFileManager::Get().FileExists(*CookMetadataFileName))
		{
			if (!OutCookMetadata->ReadFromFile(CookMetadataFileName))
			{
				UE_LOGF(LogIoStore, Error, "Failed to deserialize cook metadata file - invalid data. [%ls]", *CookMetadataFileName);
				if (EnumHasAnyFlags(InRequiredFiles, ECookMetadataFiles::CookMetadata))
				{
					return ECookMetadataFiles::None;
				}
			}
			else if (!ValidateAndOutputCookMetadata())
			{
				return ECookMetadataFiles::None;
			}
		}
		else if (CookMetadataChunkId.IsValid())
		{
			FIoBuffer Buffer;
			Buffer = InPackageStore->ReadChunk(CookMetadataChunkId).ConsumeValueOrDie();

			FLargeMemoryReader MemoryReader(Buffer.GetData(), Buffer.GetSize());
			if (!OutCookMetadata->Serialize(MemoryReader))
			{
				UE_LOGF(LogIoStore, Error, "Failed to deserialize cook metadata from package store (%ls)", *CookMetadataFileName);
				if (EnumHasAnyFlags(InRequiredFiles, ECookMetadataFiles::CookMetadata))
				{
					return ECookMetadataFiles::None;
				}
			}
			else if (!ValidateAndOutputCookMetadata())
			{
				return ECookMetadataFiles::None;
			}
		}
		else
		{
			if (EnumHasAnyFlags(InRequiredFiles, ECookMetadataFiles::CookMetadata))
			{
				UE_LOGF(LogIoStore, Error, "Failed to open and read cook metadata file %ls", *CookMetadataFileName);
				return ECookMetadataFiles::None;
			}

			UE_LOGF(LogIoStore, Display, "No cook metadata file found, checked %ls", *CookMetadataFileName);
			if (OutCookMetadataFileName)
			{
				*OutCookMetadataFileName = FString("");
			}
		}
	}


	if (OutAssetRegistryFileName)
	{
		*OutAssetRegistryFileName = MoveTemp(AssetRegistryFileName);
	}
	return ResultFiles;
}