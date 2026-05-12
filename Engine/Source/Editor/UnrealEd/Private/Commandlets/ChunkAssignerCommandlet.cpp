// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ChunkAssignerCommandlet.cpp: used to update cook output with chunk assignment.
	Updates asset registry
	Updates loc settings.
=============================================================================*/

#include "Commandlets/ChunkAssignerCommandlet.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "Async/ParallelFor.h"
#include "CookMetadata.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Internationalization/Internationalization.h"
#include "Misc/App.h"
#include "Misc/AssetRegistryInterface.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "LocalizationChunkDataGenerator.h"
#include "PipelineCacheUtilities.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/ArrayWriter.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Settings/ProjectPackagingSettings.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(ChunkAssignerCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogUnrealChunkAssigner, Log, All);

static FName CookedPathToPackageName(const FString& Line)
{
	FString Path = Line.Replace(TEXT("\\"), TEXT("/"));

	const FString ContentSeg = TEXT("/Content/");
	int32 ContentIdx = Path.Find(ContentSeg, ESearchCase::IgnoreCase);
	if (ContentIdx == INDEX_NONE)
	{
		return NAME_None;
	}

	// The local path inside the content dir, without extension
	FString LocalPath = Path.Mid(ContentIdx + ContentSeg.Len());
	int32 DotIdx;
	if (LocalPath.FindLastChar('.', DotIdx))
	{
		LocalPath = LocalPath.Left(DotIdx);
	}

	// Determine mount point from the segment before /Content/
	FString BeforeContent = Path.Left(ContentIdx);
	const FString PluginsSeg = TEXT("/Plugins/");
	int32 PluginsIdx = BeforeContent.Find(PluginsSeg, ESearchCase::IgnoreCase);
	FString MountPoint;
	if (PluginsIdx != INDEX_NONE)
	{
		int32 LastSlashIdx;
		MountPoint = BeforeContent.FindLastChar('/', LastSlashIdx)
			? BeforeContent.Mid(LastSlashIdx + 1)
			: BeforeContent;
	}
	else if (Path.Contains(TEXT("Engine/Content"), ESearchCase::IgnoreCase))
	{
		MountPoint = TEXT("Engine");
	}
	else
	{
		MountPoint = TEXT("Game");
	}

	return FName(TEXT("/") + MountPoint + TEXT("/") + LocalPath);
}

// Read chunk_assignments.json produced by OplogChunkAssigner.
// Returns a map of chunk-string (e.g. "pakchunk0") to the package names it contains.
// Returns an empty map if the file does not exist or cannot be parsed.
static TMap<FString, TArray<FName>> ReadChunkAssignmentsFromJson(const FString& ChunkManifestDir)
{
	TMap<FString, TArray<FName>> Result;

	const FString JsonPath = ChunkManifestDir / TEXT("chunk_assignments.json");
	if (!FPaths::FileExists(JsonPath))
	{
		return Result;
	}

	FString JsonContent;
	if (!FFileHelper::LoadFileToString(JsonContent, *JsonPath))
	{
		UE_LOG(LogUnrealChunkAssigner, Warning, TEXT("Failed to read %s"), *JsonPath);
		return Result;
	}

	TArray<TSharedPtr<FJsonValue>> RootArray;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonContent);
	if (!FJsonSerializer::Deserialize(Reader, RootArray))
	{
		UE_LOG(LogUnrealChunkAssigner, Warning, TEXT("Failed to parse JSON: %s"), *JsonPath);
		return Result;
	}

	for (const TSharedPtr<FJsonValue>& ChunkVal : RootArray)
	{
		const TSharedPtr<FJsonObject>* ChunkObjPtr;
		if (!ChunkVal->TryGetObject(ChunkObjPtr))
		{
			continue;
		}
		const TSharedPtr<FJsonObject>& ChunkObj = *ChunkObjPtr;

		FString ChunkName;
		if (!ChunkObj->TryGetStringField(TEXT("pakchunk_name"), ChunkName) || ChunkName.IsEmpty())
		{
			continue;
		}

		const TArray<TSharedPtr<FJsonValue>>* FilesArray;
		if (!ChunkObj->TryGetArrayField(TEXT("files"), FilesArray))
		{
			continue;
		}

		TArray<FName>& Packages = Result.FindOrAdd(ChunkName);
		for (const TSharedPtr<FJsonValue>& FileVal : *FilesArray)
		{
			const TSharedPtr<FJsonObject>* FileObjPtr;
			if (!FileVal->TryGetObject(FileObjPtr))
			{
				continue;
			}

			FString UfsPath;
			if (!(*FileObjPtr)->TryGetStringField(TEXT("ufs_path"), UfsPath) || UfsPath.IsEmpty())
			{
				continue;
			}
			FName PackageName = CookedPathToPackageName(UfsPath);
			if (PackageName != NAME_None)
			{
				Packages.Add(PackageName);
			}
		}
	}

	UE_LOG(LogUnrealChunkAssigner, Display, TEXT("ReadChunkAssignmentsFromJson: read %d chunk(s) from %s"), Result.Num(), *JsonPath);
	return Result;
}

// Inverts ReadChunkAssignmentsFromManifestFiles output from chunk→packages into package→sorted ChunkIds.
static TMap<FName, TArray<int32>> BuildPackageToChunkMap(const TMap<FString, TArray<FName>>& ChunkPackages)
{
	TMap<FName, TArray<int32>> Result;
	for (const TPair<FString, TArray<FName>>& Entry : ChunkPackages)
	{
		const int32 ChunkId = FCString::Atoi(*Entry.Key.Mid(8)); // strip "pakchunk" prefix
		for (const FName& PackageName : Entry.Value)
		{
			Result.FindOrAdd(PackageName).AddUnique(ChunkId);
		}
	}
	for (TPair<FName, TArray<int32>>& Entry : Result)
	{
		Entry.Value.Sort();
	}
	return Result;
}

static int32 UpdateAssetRegistry(
	const FString& InputPath,
	const FString& OutputPath,
	const bool bIsDevelopmentAR,
	const FAssetRegistrySerializationOptions& SaveOptions,
	const TMap<FName, TArray<int32>>& PackageChunks)
{
	FAssetRegistryState State;
	FAssetRegistrySerializationOptions LoadSerializationOptions(bIsDevelopmentAR ? UE::AssetRegistry::ESerializationTarget::ForDevelopment : UE::AssetRegistry::ESerializationTarget::ForGame);
	const FAssetRegistryLoadOptions LoadOptions(LoadSerializationOptions);
	if (!FAssetRegistryState::LoadFromDisk(*InputPath, LoadOptions, State))
	{
		UE_LOG(LogUnrealChunkAssigner, Error, TEXT("Failed to load asset registry: %s"), *InputPath);
		return 1;
	}

	// Collect updates before applying them to avoid modifying the state during enumeration.
	TArray<TPair<const FAssetData*, FAssetData>> PendingUpdates;
	State.EnumerateAllAssets([&](const FAssetData& AssetData)
		{
			if (const TArray<int32>* NewChunks = PackageChunks.Find(AssetData.PackageName))
			{
				FAssetData NewData = AssetData;
				NewData.SetChunkIDs(TConstArrayView<int32>(*NewChunks));
				PendingUpdates.Add({ &AssetData, MoveTemp(NewData) });
			}
		});
	for (TPair<const FAssetData*, FAssetData>& Updated : PendingUpdates)
	{
		State.UpdateAssetData(const_cast<FAssetData*>(Updated.Key), MoveTemp(Updated.Value));
	}

	bool bSuccessWrite = false;
	if (bIsDevelopmentAR)
	{
		FBufferArchive64 SerializedAssetRegistry;
		bSuccessWrite = State.Save(SerializedAssetRegistry, SaveOptions);
		UE::Tasks::TTask<uint64> HashTask = UE::Tasks::Launch(TEXT("HashDevelopmentAssetRegistry"),
			[&SerializedAssetRegistry]()
			{
				FMemoryView ToHash = MakeMemoryView(SerializedAssetRegistry);
				return UE::Cook::FCookMetadataState::ComputeHashOfDevelopmentAssetRegistry(ToHash);
			});
		bSuccessWrite &= FFileHelper::SaveArrayToFile(SerializedAssetRegistry, *OutputPath);
		uint64 DevArXxHash = HashTask.GetResult();

		// Update Cooked Metadata information.
		const FString CookedMetaPath = OutputPath.Replace(TEXT("DevelopmentAssetRegistry.bin"), TEXT("CookMetadata.ucookmeta"));
		if (FPaths::FileExists(CookedMetaPath))
		{
			UE::Cook::FCookMetadataState MetadataState;
			MetadataState.ReadFromFile(CookedMetaPath);
			MetadataState.SetAssociatedDevelopmentAssetRegistryHash(DevArXxHash);
			MetadataState.SaveToFile(CookedMetaPath);
		}
	}
	else
	{
		FArrayWriter SerializedAssetRegistry;
		SerializedAssetRegistry.SetFilterEditorOnly(true);
		bSuccessWrite = State.Save(SerializedAssetRegistry, SaveOptions);
		bSuccessWrite &= FFileHelper::SaveArrayToFile(SerializedAssetRegistry, *OutputPath);
	}
	if (!bSuccessWrite)
	{
		UE_LOG(LogUnrealChunkAssigner, Error, TEXT("Failed to write asset registry: %s"), *OutputPath);
		return 1;
	}

	UE_LOG(LogUnrealChunkAssigner, Display, TEXT("Updated asset registry: %s"), *OutputPath);
	return 0;
}

static int32 GenerateLocalizationByChunk(const FString& CookOutputDir, const ITargetPlatform* TargetPlatform, const TMap<FString, TArray<FName>>& ChunkPackages)
{
	GetMutableDefault<UProjectPackagingSettings>()->ReloadConfig();
	const UProjectPackagingSettings* const PackagingSettings = GetDefault<UProjectPackagingSettings>();
	const int32 CatchAllChunkId = PackagingSettings->LocalizationTargetCatchAllChunkId;

	// Build the list of localization targets to chunk, applying the same blocklist filtering as the cook
	TArray<FString> LocalizationTargetsToChunk = PackagingSettings->LocalizationTargetsToChunk;
	{
		TArray<FString> BlocklistLocalizationTargets;
		GConfig->GetArray(TEXT("Staging"), TEXT("DisallowedLocalizationTargets"), BlocklistLocalizationTargets, GGameIni);
		if (BlocklistLocalizationTargets.Num() > 0)
		{
			LocalizationTargetsToChunk.RemoveAll([&BlocklistLocalizationTargets](const FString& InLocalizationTarget)
			{
				return BlocklistLocalizationTargets.Contains(InLocalizationTarget);
			});
		}
	}
	if (LocalizationTargetsToChunk.IsEmpty())
	{
		UE_LOG(LogUnrealChunkAssigner, Display, TEXT("No localization targets to chunk; skipping GenerateLocalizationByChunk"));
		return 0;
	}

	// Discover which cultures to process. Allow explicit override via -COOKCULTURES=en+fr+de+...
	TArray<FString> CookCultures;
	FString CulturesOverride;
	if (FParse::Value(FCommandLine::Get(), TEXT("COOKCULTURES="), CulturesOverride))
	{
		CulturesOverride.ParseIntoArray(CookCultures, TEXT("+"), true);
	}
	else
	{
		CookCultures = PackagingSettings->CulturesToStage;
	}
	TArray<FString> AllCulturesToCook(CookCultures);
	for (const FString& CultureName : CookCultures)
	{
		const TArray<FString> PrioritizedCultureNames = FInternationalization::Get().GetPrioritizedCultureNames(CultureName);
		for (const FString& PrioritizedCultureName : PrioritizedCultureNames)
		{
			AllCulturesToCook.AddUnique(PrioritizedCultureName);
		}
	}
	AllCulturesToCook.Sort();
	if (AllCulturesToCook.IsEmpty())
	{
		UE_LOG(LogUnrealChunkAssigner, Warning, TEXT("No cultures discovered for localization chunking; skipping"));
		return 0;
	}

	const FString LocalizationContentRoot  = FPaths::Combine(CookOutputDir, FApp::GetProjectName(), TEXT("Content"),  TEXT("Localization"));
	const FString LocalizationMetadataRoot = FPaths::Combine(CookOutputDir, FApp::GetProjectName(), TEXT("Metadata"), TEXT("Localization"));

	FLocalizationChunkDataGenerator Generator(CatchAllChunkId, MoveTemp(LocalizationTargetsToChunk), MoveTemp(AllCulturesToCook));
	for (const TPair<FString, TArray<FName>>& Entry : ChunkPackages)
	{
		const int32 ChunkId = FCString::Atoi(*Entry.Key.Mid(8)); // strip "pakchunk"
		const TSet<FName> PackageSet(Entry.Value);
		TArray<FString> OutFiles;
		Generator.GenerateChunkDataFilesForPaths(ChunkId, PackageSet, TargetPlatform, LocalizationContentRoot, LocalizationMetadataRoot, OutFiles);
	}

	UE_LOG(LogUnrealChunkAssigner, Display, TEXT("GenerateLocalizationByChunk complete: %d chunks processed"), ChunkPackages.Num());
	return 0;
}

int32 UChunkAssignerCommandlet::Main(const FString& CmdLineParams)
{
	FString CookDir;
	if (!FParse::Value(FCommandLine::Get(), TEXT("CookDir="), CookDir))
	{
		UE_LOG(LogUnrealChunkAssigner, Error, TEXT("-CookDir is required"));
		return 1;
	}

	FString PlatformName;
	if (!FParse::Value(FCommandLine::Get(), TEXT("Platform="), PlatformName))
	{
		UE_LOG(LogUnrealChunkAssigner, Error, TEXT("-Platform is required"));
		return 1;
	}

	// Resolve ITargetPlatform
	ITargetPlatformManagerModule* TPM = GetTargetPlatformManager();
	if (!TPM)
	{
		UE_LOG(LogUnrealChunkAssigner, Error, TEXT("ITargetPlatformManagerModule not available"));
		return 1;
	}
	const ITargetPlatform* TargetPlatform = TPM->FindTargetPlatform(PlatformName);
	if (!TargetPlatform)
	{
		UE_LOG(LogUnrealChunkAssigner, Error, TEXT("Unknown platform: %s"), *PlatformName);
		return 1;
	}

	const FString ChunkManifestDir = FPaths::Combine(CookDir, FApp::GetProjectName(), TEXT("Metadata"), TEXT("ChunkManifest"));

	// Prefer the JSON produced by OplogChunkAssigner; fall back to legacy pakchunkN.txt manifests.
	TMap<FString, TArray<FName>> ChunkPackages = ReadChunkAssignmentsFromJson(ChunkManifestDir);
	if (ChunkPackages.IsEmpty())
	{
		UE_LOG(LogUnrealChunkAssigner, Error, TEXT("No chunk manifests found in %s"), *ChunkManifestDir);
		return 0;
	}

	const TMap<FName, TArray<int32>> PackageChunks = BuildPackageToChunkMap(ChunkPackages);

	FString AssetRegistryFile;
	if (FParse::Value(FCommandLine::Get(), TEXT("AssetRegistryFile="), AssetRegistryFile))
	{
		FString OutputFile = AssetRegistryFile;
		FParse::Value(FCommandLine::Get(), TEXT("AssetRegistryOutputFile="), OutputFile);

		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		FAssetRegistrySerializationOptions SaveOptions;
		AssetRegistry.InitializeSerializationOptions(SaveOptions, TargetPlatform, UE::AssetRegistry::ESerializationTarget::ForGame);
		SaveOptions.bSerializeAssetRegistry = true;

		if (int32 Ret = UpdateAssetRegistry(AssetRegistryFile, OutputFile, false, SaveOptions, PackageChunks))
		{
			return Ret;
		}
	}

	FString DevAssetRegistryFile;
	if (FParse::Value(FCommandLine::Get(), TEXT("DevelopmentAssetRegistryFile="), DevAssetRegistryFile))
	{
		FString OutputFile = DevAssetRegistryFile;
		FParse::Value(FCommandLine::Get(), TEXT("DevelopmentAssetRegistryOutputFile="), OutputFile);

		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		FAssetRegistrySerializationOptions DevSaveOptions;
		AssetRegistry.InitializeSerializationOptions(DevSaveOptions, TargetPlatform, UE::AssetRegistry::ESerializationTarget::ForDevelopment);
		DevSaveOptions.bKeepDevelopmentAssetRegistryTags = true;

		if (int32 Ret = UpdateAssetRegistry(DevAssetRegistryFile, OutputFile, true, DevSaveOptions, PackageChunks))
		{
			return Ret;
		}
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("GenerateLocalization")))
	{
		if (int32 Ret = GenerateLocalizationByChunk(CookDir, TargetPlatform, ChunkPackages))
		{
			return Ret;
		}
	}

	return 0;
}
