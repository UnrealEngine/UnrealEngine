// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JoinCookOutputsCommandlet.h"

#include "AssetRegistry/AssetRegistryState.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CookedPackageStore.h"
#include "ZenStoreHttpClient.h" // needed for FCookedPackageStore's TUniquePtr<FZenStoreHttpClient> dtor (complete type)
#include "CookMetadata.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "IO/IoBuffer.h"
#include "Memory/MemoryView.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/ArrayWriter.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/LargeMemoryReader.h"
#include "Tasks/Task.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(JoinCookOutputsCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogJoinCookOutputs, Log, All);

namespace
{
	/** Splits a ';'-separated directory list into non-empty, trimmed, normalized entries. */
	TArray<FString> ParseStoreDirList(const FString& InList)
	{
		TArray<FString> Result;
		InList.ParseIntoArray(Result, TEXT(";"), /*InCullEmpty*/ true);
		for (FString& Entry : Result)
		{
			Entry.TrimStartAndEndInline();
			FPaths::NormalizeDirectoryName(Entry);
		}
		Result.RemoveAll([](const FString& Entry) { return Entry.IsEmpty(); });
		return Result;
	}
}

int32 UJoinCookOutputsCommandlet::Main(const FString& FullCommandLine)
{
	UE_LOGF(LogJoinCookOutputs, Log, "====================================================================================");
	UE_LOGF(LogJoinCookOutputs, Log, "Joining AssetRegistry data from base cook + UEFN module Zen snapshots");
	UE_LOGF(LogJoinCookOutputs, Log, "====================================================================================");

	FString BaseCookDir;
	if (!FParse::Value(FCommandLine::Get(), TEXT("BaseCookDir="), BaseCookDir))
	{
		UE_LOGF(LogJoinCookOutputs, Error, " -BaseCookDir= was not defined on the commandline");
		return -1;
	}
	FPaths::NormalizeDirectoryName(BaseCookDir);

	FString Platform;
	if (!FParse::Value(FCommandLine::Get(), TEXT("Platform="), Platform))
	{
		UE_LOGF(LogJoinCookOutputs, Error, " -Platform= was not defined on the commandline");
		return -1;
	}

	ProjectName = TEXT("");
	if (!FParse::Value(FCommandLine::Get(), TEXT("ProjectName="), ProjectName))
	{
		ProjectName = FApp::GetProjectName();
	}

	// The DevelopmentAssetRegistry.bin path relative to the cook root, both as a loose file on disk and
	// as the client path of the registry chunk inside an imported oplog. Overridable for non-standard layouts.
	FString DevArClientPath = ProjectName / TEXT("Metadata") / TEXT("DevelopmentAssetRegistry.bin");
	FParse::Value(FCommandLine::Get(), TEXT("DevARClientPath="), DevArClientPath);

	FString ModuleStoreDirsArg;
	FParse::Value(FCommandLine::Get(), TEXT("ModuleStoreDirs="), ModuleStoreDirsArg);
	const TArray<FString> ModuleStoreDirs = ParseStoreDirList(ModuleStoreDirsArg);

	ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().FindTargetPlatform(Platform);
	if (!TargetPlatform)
	{
		UE_LOGF(LogJoinCookOutputs, Error, "Unable to find target platform for %ls", *Platform);
		return -1;
	}

	// Combined registry accumulator. Start empty and Append every source (base first so later modules win
	// on collision).
	FAssetRegistryState CombinedDevARState;

	auto AppendSource = [&CombinedDevARState](const FString& Label, FAssetRegistryState&& SourceState)
	{
		FAssetRegistrySerializationOptions CombineOptions(UE::AssetRegistry::ESerializationTarget::ForDevelopment);
		// Combining the output of separate cooks: keep the fuller Development tag set.
		CombineOptions.bKeepDevelopmentAssetRegistryTags = true;

		FAssetRegistryAppendResult AppendResult;
		CombinedDevARState.InitializeFromExisting(SourceState, CombineOptions, FAssetRegistryState::EInitializationMode::Append, &AppendResult);
		if (AppendResult.UpdatedAssets.Num() > 0)
		{
			// Packages present in more than one source. Last source wins; report so overlaps are visible.
			UE_LOGF(LogJoinCookOutputs, Log, "Merged %ls: %d asset(s) overlapped an already-merged source and were overwritten.", *Label, AppendResult.UpdatedAssets.Num());
		}
	};

	// Base cook registry (loose DevelopmentAssetRegistry.bin copied next to the base snapshot).
	{
		FAssetRegistryState BaseState;
		if (LoadDevelopmentAssetRegistry(BaseCookDir, DevArClientPath, BaseState))
		{
			UE_LOGF(LogJoinCookOutputs, Log, "Merging base DevAR from (%ls)", *BaseCookDir);
			AppendSource(FString::Printf(TEXT("base '%s'"), *BaseCookDir), MoveTemp(BaseState));
		}
		else
		{
			UE_LOGF(LogJoinCookOutputs, Warning, "Unable to load base DevAR under (%ls); merged registry will contain module data only.", *BaseCookDir);
		}
	}

	// Module registries, one per imported Zen snapshot.
	int32 MergedModuleCount = 0;
	for (const FString& ModuleStoreDir : ModuleStoreDirs)
	{
		FAssetRegistryState ModuleState;
		if (LoadDevelopmentAssetRegistry(ModuleStoreDir, DevArClientPath, ModuleState))
		{
			UE_LOGF(LogJoinCookOutputs, Log, "Merging module DevAR from (%ls)", *ModuleStoreDir);
			AppendSource(FString::Printf(TEXT("module '%s'"), *ModuleStoreDir), MoveTemp(ModuleState));
			++MergedModuleCount;
		}
		else
		{
			UE_LOGF(LogJoinCookOutputs, Warning, "Skipping module store (%ls): no DevelopmentAssetRegistry available on disk or in its Zen oplog.", *ModuleStoreDir);
		}
	}
	UE_LOGF(LogJoinCookOutputs, Log, "Merged %d of %d module registries into the base cook.", MergedModuleCount, ModuleStoreDirs.Num());

	// Write the combined registries back into the base cook's Metadata folder.
	const FString MetadataDir = BaseCookDir / ProjectName / TEXT("Metadata");
	if (!SaveCombinedAssetRegistries(CombinedDevARState, MetadataDir, TargetPlatform))
	{
		return -1;
	}

	return 0;
}

bool UJoinCookOutputsCommandlet::LoadDevelopmentAssetRegistry(const FString& CookedDir, const FString& DevArClientPath, FAssetRegistryState& OutState) const
{
	const FAssetRegistrySerializationOptions DevSerializationOptions(UE::AssetRegistry::ESerializationTarget::ForDevelopment);
	const FAssetRegistryLoadOptions DevLoadOptions(DevSerializationOptions);

	// Loose DevelopmentAssetRegistry.bin on disk.
	const FString LooseDevArPath = CookedDir / DevArClientPath;
	if (FPaths::FileExists(LooseDevArPath) && FAssetRegistryState::LoadFromDisk(*LooseDevArPath, DevLoadOptions, OutState))
	{
		return true;
	}

	const FString ProjectStorePath = CookedDir / TEXT("ue.projectstore");
	if (!FPaths::FileExists(ProjectStorePath))
	{
		return false;
	}

	FCookedPackageStore PackageStore(CookedDir);
	if (!PackageStore.LoadProjectStore(*ProjectStorePath).IsOk())
	{
		return false;
	}

	// DevelopmentAssetRegistry.bin from the Zen oplog. FilenameToChunkIdMap is keyed on
	// NormalizeFilename(CookedDir / <relative client path>) (see FCookedPackageStore::ParseOplog), so look up the
	// full loose path — the same key ChunkAssignerCommandlet::LoadAssetRegistryState uses.
	FString NormalizedChunkKey = LooseDevArPath;
	FPaths::NormalizeFilename(NormalizedChunkKey);
	if (const FIoChunkId DevArChunkId = PackageStore.GetChunkIdFromFileName(NormalizedChunkKey); DevArChunkId.IsValid())
	{
		if (TIoStatusOr<FIoBuffer> ReadResult = PackageStore.ReadChunk(DevArChunkId); ReadResult.IsOk())
		{
			FIoBuffer Buffer = ReadResult.ConsumeValueOrDie();
			FLargeMemoryReader Reader(Buffer.GetData(), Buffer.GetSize());
			if (OutState.Load(Reader, DevLoadOptions))
			{
				return true;
			}
		}
	}

	// No DevelopmentAssetRegistry.bin (expected for cloud-cooked UEFN GameFeature modules). Fall back to the
	// module's RUNTIME AssetRegistry.bin, read-only, loaded ForGame.
	return LoadRuntimeAssetRegistryFromStore(PackageStore, OutState);
}

bool UJoinCookOutputsCommandlet::LoadRuntimeAssetRegistryFromStore(FCookedPackageStore& PackageStore, FAssetRegistryState& OutState) const
{
	if (!PackageStore.HasZenStoreClient())
	{
		return false;
	}
	UE::FZenStoreHttpClient* ZenClient = PackageStore.GetZenStoreClient();
	if (!ZenClient)
	{
		return false;
	}

	// The oplog carries a per-module GUID in the runtime registry's client path
	// (/{project}/Plugins/GameFeatures/<guid>/AssetRegistry.bin) and FCookedPackageStore exposes no enumeration,
	// so list the oplog's files and pick the single AssetRegistry.bin. The id/clientpath schema mirrors
	// ZenStoreWriter's use of GetFiles().
	TIoStatusOr<FCbObject> FilesStatus = ZenClient->GetFiles().Get();
	if (!FilesStatus.IsOk())
	{
		return false;
	}

	FCbObject FilesObj = FilesStatus.ConsumeValueOrDie();
	FIoChunkId RuntimeArChunkId = FIoChunkId::InvalidChunkId;
	for (FCbField& FileEntry : FilesObj["files"])
	{
		FCbObject FileObj = FileEntry.AsObject();
		const FString ClientPath = FString(FileObj["clientpath"].AsString());
		if (FPaths::GetCleanFilename(ClientPath).Equals(TEXT("AssetRegistry.bin"), ESearchCase::IgnoreCase))
		{
			RuntimeArChunkId.Set(FileObj["id"].AsObjectId().GetView());
			break;
		}
	}

	if (!RuntimeArChunkId.IsValid())
	{
		return false;
	}

	TIoStatusOr<FIoBuffer> ReadResult = PackageStore.ReadChunk(RuntimeArChunkId);
	if (!ReadResult.IsOk())
	{
		return false;
	}

	// Load the RUNTIME registry the "slightly different way": ForGame options (editor-only data was filtered out
	// at save time) rather than ForDevelopment. Precedent: ChunkAssignerCommandlet::LoadAssetRegistryState.
	const FAssetRegistrySerializationOptions RuntimeSerializationOptions(UE::AssetRegistry::ESerializationTarget::ForGame);
	const FAssetRegistryLoadOptions RuntimeLoadOptions(RuntimeSerializationOptions);
	FIoBuffer Buffer = ReadResult.ConsumeValueOrDie();
	FLargeMemoryReader Reader(Buffer.GetData(), Buffer.GetSize());
	return OutState.Load(Reader, RuntimeLoadOptions);
}

bool UJoinCookOutputsCommandlet::SaveCombinedAssetRegistries(FAssetRegistryState& CombinedState, const FString& MetadataDir, ITargetPlatform* TargetPlatform) const
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	// --- Development registry (keeps editor-only + development tags). ---
	{
		FAssetRegistrySerializationOptions DevSaveOptions;
		AssetRegistry.InitializeSerializationOptions(DevSaveOptions, TargetPlatform, UE::AssetRegistry::ESerializationTarget::ForDevelopment);

		FBufferArchive64 SerializedDevAssetRegistry;
		if (!CombinedState.Save(SerializedDevAssetRegistry, DevSaveOptions))
		{
			UE_LOGF(LogJoinCookOutputs, Error, "Failed to serialize combined DevelopmentAssetRegistry");
			return false;
		}

		// The runtime container-creation step verifies the DevAR against a hash stored in CookMetadata, so
		// compute it now (off-thread) and re-stamp the metadata below.
		UE::Tasks::TTask<uint64> HashTask = UE::Tasks::Launch(TEXT("HashDevelopmentAssetRegistry"),
			[&SerializedDevAssetRegistry]()
			{
				FMemoryView ToHash = MakeMemoryView(SerializedDevAssetRegistry);
				return UE::Cook::FCookMetadataState::ComputeHashOfDevelopmentAssetRegistry(ToHash);
			});

		const FString DevArSavePath = MetadataDir / TEXT("DevelopmentAssetRegistry.bin");
		UE_LOGF(LogJoinCookOutputs, Log, "Saving merged DevelopmentAssetRegistry to (%ls)", *DevArSavePath);
		if (!FFileHelper::SaveArrayToFile(SerializedDevAssetRegistry, *DevArSavePath))
		{
			UE_LOGF(LogJoinCookOutputs, Error, "Failed to write (%ls)", *DevArSavePath);
			return false;
		}

		const uint64 DevArXxHash = HashTask.GetResult();
		const FString CookedMetaPath = MetadataDir / TEXT("CookMetadata.ucookmeta");
		if (FPaths::FileExists(CookedMetaPath))
		{
			UE::Cook::FCookMetadataState MetadataState;
			MetadataState.ReadFromFile(CookedMetaPath);
			MetadataState.SetAssociatedDevelopmentAssetRegistryHash(DevArXxHash);
			MetadataState.SaveToFile(CookedMetaPath);
		}
	}

	// --- Runtime registry (editor-only data filtered out). ---
	{
		FAssetRegistrySerializationOptions SaveOptions;
		AssetRegistry.InitializeSerializationOptions(SaveOptions, TargetPlatform, UE::AssetRegistry::ESerializationTarget::ForGame);
		SaveOptions.bSerializeAssetRegistry = true;

		FArrayWriter SerializedAssetRegistry;
		SerializedAssetRegistry.SetFilterEditorOnly(true);
		if (!CombinedState.Save(SerializedAssetRegistry, SaveOptions))
		{
			UE_LOGF(LogJoinCookOutputs, Error, "Failed to serialize combined runtime AssetRegistry");
			return false;
		}

		const FString AssetRegistrySavePath = MetadataDir / TEXT("AssetRegistry.bin");
		UE_LOGF(LogJoinCookOutputs, Log, "Saving merged AssetRegistry to (%ls)", *AssetRegistrySavePath);
		if (!FFileHelper::SaveArrayToFile(SerializedAssetRegistry, *AssetRegistrySavePath))
		{
			UE_LOGF(LogJoinCookOutputs, Error, "Failed to write (%ls)", *AssetRegistrySavePath);
			return false;
		}
	}

	return true;
}
