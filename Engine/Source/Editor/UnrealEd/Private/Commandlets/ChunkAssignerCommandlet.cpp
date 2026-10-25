// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ChunkAssignerCommandlet.cpp: used to update cook output with chunk assignment.
	Updates asset registry
	Updates loc settings.
=============================================================================*/

#include "Commandlets/ChunkAssignerCommandlet.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/PackageStore.h"
#include "Async/ParallelFor.h"
#include "CookedPackageStore.h"
#include "CookMetadata.h"
#include "Engine/AssetManager.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "IO/IoBuffer.h"
#include "IoStoreChunkAssignment.h"
#include "Serialization/LargeMemoryReader.h"
#include "Misc/App.h"
#include "Misc/AssetRegistryInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "LocalizationChunkAssignment.h"
#include "PipelineCacheUtilities.h"
#include "Serialization/ArrayWriter.h"
#include "Serialization/BufferArchive.h"
#include "Templates/UniquePtr.h"
#include "ZenStoreHttpClient.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(ChunkAssignerCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogUnrealChunkAssigner, Log, All);

// Inverts a chunk→packages map into package→sorted ChunkIds.
static TMap<FName, TArray<int32>> BuildPackageToChunkMap(const TMap<FString, TArray<FName>>& ChunkPackages, const TMap<FString, int32>& NamedChunkNameToId)
{
	TMap<FName, TArray<int32>> Result;
	for (const TPair<FString, TArray<FName>>& Entry : ChunkPackages)
	{
		const int32 ChunkId = UE::LocalizationChunking::ResolveContainerChunkId(Entry.Key, NamedChunkNameToId);
		if (ChunkId == INDEX_NONE)
		{
			continue;
		}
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

// Loads AllChunksInfo.csv into Lines, preferring the on-disk copy and falling back to the Zen package
// store. Like the cooked registries, the loose CSV can exist only in the oplog on a snapshot-import
// machine. Returns false when the file is available in neither location.
static bool LoadAllChunksInfoCsv(const FString& CsvPath, const FString& CookDir, TArray<FString>& OutLines)
{
	if (FPaths::FileExists(CsvPath))
	{
		return FFileHelper::LoadFileToStringArray(OutLines, *CsvPath);
	}

	if (CookDir.IsEmpty())
	{
		return false;
	}

	FCookedPackageStore PackageStore(CookDir);
	const FString ProjectStorePath = FPaths::Combine(CookDir, TEXT("ue.projectstore"));
	if (!PackageStore.LoadProjectStore(*ProjectStorePath).IsOk())
	{
		return false;
	}

	// FilenameToChunkIdMap keys are normalized full paths; match that normalization before the lookup.
	FString NormalizedCsvPath = CsvPath;
	FPaths::NormalizeFilename(NormalizedCsvPath);
	const FIoChunkId ChunkId = PackageStore.GetChunkIdFromFileName(NormalizedCsvPath);
	if (!ChunkId.IsValid())
	{
		return false;
	}

	TIoStatusOr<FIoBuffer> ReadResult = PackageStore.ReadChunk(ChunkId);
	if (!ReadResult.IsOk())
	{
		return false;
	}

	FIoBuffer Buffer = ReadResult.ConsumeValueOrDie();
	FString CsvContents;
	FFileHelper::BufferToString(CsvContents, Buffer.GetData(), static_cast<int32>(Buffer.GetSize()));
	CsvContents.ParseIntoArrayLines(OutLines, /*bCullEmpty*/ false);
	while (OutLines.Num() > 0 && OutLines.Last().IsEmpty())
	{
		OutLines.Pop(EAllowShrinking::No);
	}
	return true;
}

// Package -> class ("meta.cook.package.class") read from the oplog (the same oplog the chunk assignment came from)
// and cached. ZenStoreClient is the client the chunk assignment was read with, already opened on that oplog.
static const TMap<FName, FString>& GetOplogPackageClassMap(UE::FZenStoreHttpClient& ZenStoreClient, const FString& ProjectId, const FString& OplogId)
{
	static const TMap<FName, FString> ClassMap = [&ZenStoreClient, ProjectId, OplogId]() -> TMap<FName, FString>
	{
		TMap<FName, FString> Result;

		if (!ZenStoreClient.IsConnected())
		{
			UE_LOGF(LogUnrealChunkAssigner, Warning,
				"AllChunksInfo.csv: could not connect to Zen (%ls.%ls) to read package classes; added rows will use class 'unknown'.",
				*ProjectId, *OplogId);
			return Result;
		}

		// Do NOT trim by referenced set: the embedded packages we look up are exactly the ones with no referencers,
		// which a trimmed oplog would drop.
		TIoStatusOr<FCbObject> OplogStatus = ZenStoreClient.GetOplog(/*bTrimByReferencedset*/ false).Get();
		if (!OplogStatus.IsOk())
		{
			UE_LOGF(LogUnrealChunkAssigner, Warning,
				"AllChunksInfo.csv: could not read oplog %ls.%ls to source package classes; added rows will use class 'unknown'.",
				*ProjectId, *OplogId);
			return Result;
		}

		FCbObject OplogObject = OplogStatus.ConsumeValueOrDie();
		for (FCbFieldView EntryField : OplogObject["entries"].AsArrayView())
		{
			FCbObjectView EntryObj = EntryField.AsObjectView();
			const FPackageStoreEntryResource PackageEntry = FPackageStoreEntryResource::FromCbObject(EntryObj["packagestoreentry"].AsObjectView());
			const FName PackageName = PackageEntry.PackageName;
			if (PackageName.IsNone())
			{
				continue;
			}

			// meta -> cook -> package -> class; any missing level yields an empty view (package left as "unknown").
			const FUtf8StringView ClassView = EntryObj["meta"].AsObjectView()["cook"].AsObjectView()["package"].AsObjectView()["class"].AsString();
			if (!ClassView.IsEmpty())
			{
				Result.Add(PackageName, FString(ClassView));
			}
		}
		return Result;
	}();

	return ClassMap;
}

static int32 UpdateAllChunksInfoCsv(const FString& CsvPath, const FString& CookDir, UE::FZenStoreHttpClient& ZenStoreClient, const FString& ProjectId, const FString& OplogId, const TMap<FName, int64>& PackageSizes, const TMap<FName, TArray<int32>>& PackageChunks)
{
	TArray<FString> Lines;
	if (!LoadAllChunksInfoCsv(CsvPath, CookDir, Lines))
	{
		// AllChunksInfo.csv is an optional debug artifact; absence from both disk and the Zen store is not
		// an error. Skip the chunk-id rewrite without warning.
		UE_LOGF(LogUnrealChunkAssigner, Display, "No AllChunksInfo.csv found on disk or in the Zen store at %ls; skipping", *CsvPath);
		return 0;
	}
	if (Lines.Num() <= 1)
	{
		return 0; // header only or empty
	}

	// A cooked object emits one row per chunk it belongs to, and those rows are contiguous in the
	// object-path-sorted CSV. Track, per object, how many of the package's new chunks we've placed
	// so multi-chunk packages map their rows to distinct chunk ids. Identity = package + class + size,
	// the columns that stay constant across an object's per-chunk rows.
	TMap<FString, int32> ObjectRowCursor;
	int32 RewrittenRows = 0;
	int32 SurplusRows = 0;

	// Every package that already has a row, so packages assigned a chunk but absent from the CSV can be added below.
	TSet<FName> PackagesInCsv;

	// Line 0 is the header; leave it untouched.
	for (int32 LineIndex = 1; LineIndex < Lines.Num(); ++LineIndex)
	{
		FString& Line = Lines[LineIndex];
		if (Line.IsEmpty())
		{
			continue;
		}

		TArray<FString> Cols;
		Line.ParseIntoArray(Cols, TEXT(","), false);
		if (Cols.Num() < 6)
		{
			continue; // not a well-formed data row; leave untouched
		}

		const FName PackageName(*Cols[1]);
		PackagesInCsv.Add(PackageName);
		const TArray<int32>* NewChunks = PackageChunks.Find(PackageName);
		if (!NewChunks || NewChunks->Num() == 0)
		{
			continue; // package not reassigned; leave row untouched
		}

		const FString ObjectKey = Cols[1] + TEXT("|") + Cols[2] + TEXT("|") + Cols[4];
		int32& Cursor = ObjectRowCursor.FindOrAdd(ObjectKey);
		if (Cursor >= NewChunks->Num())
		{
			// Package now occupies fewer chunks than it has rows here. In-place mode neither adds
			// nor removes rows, so this surplus row is left as-is.
			++SurplusRows;
			continue;
		}

		const int32 NewChunkId = (*NewChunks)[Cursor];

		FString OtherChunks;
		if (NewChunks->Num() == 1)
		{
			OtherChunks = TEXT("None");
		}
		else
		{
			for (int32 ChunkId : *NewChunks)
			{
				if (ChunkId != NewChunkId)
				{
					if (!OtherChunks.IsEmpty())
					{
						OtherChunks += TEXT(" ");
					}
					OtherChunks += FString::FromInt(ChunkId);
				}
			}
		}

		Line = FString::Printf(TEXT("%d,%s,%s,%s,%s,%s"),
			NewChunkId, *Cols[1], *Cols[2], *Cols[3], *Cols[4], *OtherChunks);

		++Cursor;
		++RewrittenRows;
	}

	// Add a row for every package assigned a chunk that has no row yet.
	int32 AddedRows = 0;
	{
		TArray<FName> MissingPackages;
		MissingPackages.Reserve(PackageChunks.Num());
		for (const TPair<FName, TArray<int32>>& Entry : PackageChunks)
		{
			if (Entry.Value.Num() > 0 && !PackagesInCsv.Contains(Entry.Key))
			{
				MissingPackages.Add(Entry.Key);
			}
		}

		if (MissingPackages.Num() > 0)
		{
			const TMap<FName, FString>& PackageClasses = GetOplogPackageClassMap(ZenStoreClient, ProjectId, OplogId);

			for (const FName& Package : MissingPackages)
			{
				const TArray<int32>* NewChunks = PackageChunks.Find(Package);
				if (!NewChunks || NewChunks->Num() == 0)
				{
					continue;
				}

				const int64* SizePtr = PackageSizes.Find(Package);
				const int64 FileSize = SizePtr ? *SizePtr : 0;
				const FString* ClassPtr = PackageClasses.Find(Package);
				const FString ClassPath = ClassPtr ? *ClassPtr : FString(TEXT("unknown"));

				for (const int32 NewChunkId : *NewChunks)
				{
					FString OtherChunks;
					if (NewChunks->Num() == 1)
					{
						OtherChunks = TEXT("None");
					}
					else
					{
						for (const int32 ChunkId : *NewChunks)
						{
							if (ChunkId != NewChunkId)
							{
								if (!OtherChunks.IsEmpty())
								{
									OtherChunks += TEXT(" ");
								}
								OtherChunks += FString::FromInt(ChunkId);
							}
						}
					}

					Lines.Add(FString::Printf(TEXT("%d,%s,%s,Hard,%lld,%s"),
						NewChunkId, *Package.ToString(), *ClassPath, FileSize, *OtherChunks));
					++AddedRows;
				}
			}
		}
	}

	FString Combined;
	{
		int32 Length = 1;
		for (const FString& Line : Lines)
		{
			Length += Line.Len() + 1;
		}
		Combined.Reserve(Length);
		for (const FString& Line : Lines)
		{
			if (Line.IsEmpty())
			{
				continue;
			}
			Combined += Line;
			Combined.AppendChar(TEXT('\n'));
		}
	}

	TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileWriter(*CsvPath));
	if (!Ar)
	{
		UE_LOGF(LogUnrealChunkAssigner, Error, "Failed to write AllChunksInfo.csv: %ls", *CsvPath);
		return 1;
	}
	auto AnsiCsv = StringCast<ANSICHAR>(*Combined, Combined.Len());
	Ar->Serialize(const_cast<ANSICHAR*>(AnsiCsv.Get()), AnsiCsv.Length() * sizeof(ANSICHAR));
	if (!Ar->Close() || Ar->IsError())
	{
		UE_LOGF(LogUnrealChunkAssigner, Error, "Failed to write AllChunksInfo.csv: %ls", *CsvPath);
		return 1;
	}

	if (SurplusRows > 0)
	{
		UE_LOGF(LogUnrealChunkAssigner, Display,
			"Updated AllChunksInfo.csv: rewrote %d row(s), added %d row(s); left %d surplus row(s) unchanged (package now in fewer chunks): %ls",
			RewrittenRows, AddedRows, SurplusRows, *CsvPath);
	}
	else
	{
		UE_LOGF(LogUnrealChunkAssigner, Display, "Updated AllChunksInfo.csv: rewrote %d row(s), added %d row(s): %ls", RewrittenRows, AddedRows, *CsvPath);
	}
	return 0;
}

// Loads a cooked asset registry, preferring the on-disk copy (it carries the post-writeback hash) and
// falling back to the Zen package store. On a snapshot-import machine the cooked AssetRegistry.bin /
// DevelopmentAssetRegistry.bin can exist only in the Zen store, so materialize the loose file from the
// same oplog when it is missing on disk. The input path doubles as the package-store key for that lookup.
static bool LoadAssetRegistryState(
	const FString& InputPath,
	const FString& CookDir,
	const bool bIsDevelopmentAR,
	FAssetRegistryState& OutState)
{
	const FAssetRegistrySerializationOptions LoadSerializationOptions(bIsDevelopmentAR ? UE::AssetRegistry::ESerializationTarget::ForDevelopment : UE::AssetRegistry::ESerializationTarget::ForGame);
	const FAssetRegistryLoadOptions LoadOptions(LoadSerializationOptions);

	if (FPaths::FileExists(InputPath) && FAssetRegistryState::LoadFromDisk(*InputPath, LoadOptions, OutState))
	{
		return true;
	}

	if (CookDir.IsEmpty())
	{
		return false;
	}

	FCookedPackageStore PackageStore(CookDir);
	const FString ProjectStorePath = FPaths::Combine(CookDir, TEXT("ue.projectstore"));
	if (!PackageStore.LoadProjectStore(*ProjectStorePath).IsOk())
	{
		return false;
	}

	// FilenameToChunkIdMap keys are normalized full paths; match that normalization before the lookup.
	FString NormalizedInputPath = InputPath;
	FPaths::NormalizeFilename(NormalizedInputPath);
	const FIoChunkId ChunkId = PackageStore.GetChunkIdFromFileName(NormalizedInputPath);
	if (!ChunkId.IsValid())
	{
		return false;
	}

	TIoStatusOr<FIoBuffer> ReadResult = PackageStore.ReadChunk(ChunkId);
	if (!ReadResult.IsOk())
	{
		return false;
	}

	FIoBuffer Buffer = ReadResult.ConsumeValueOrDie();
	FLargeMemoryReader Reader(Buffer.GetData(), Buffer.GetSize());
	return OutState.Load(Reader, LoadOptions);
}

static int32 UpdateAssetRegistry(
	const FString& InputPath,
	const FString& OutputPath,
	const FString& CookDir,
	const bool bIsDevelopmentAR,
	const FAssetRegistrySerializationOptions& SaveOptions,
	const TMap<FName, TArray<int32>>& PackageChunks)
{
	FAssetRegistryState State;
	if (!LoadAssetRegistryState(InputPath, CookDir, bIsDevelopmentAR, State))
	{
		// Neither the disk copy nor the Zen store had the registry. Skip the chunk-id rewrite rather than
		// failing the commandlet, so the rest of staging can proceed.
		UE_LOGF(LogUnrealChunkAssigner, Warning,
			"Could not load asset registry from disk or the Zen store; skipping chunk-id rewrite for %ls",
			*InputPath);
		return 0;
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

		// Reassigning chunks rewrites the development asset registry, so the cook metadata's associated-registry
		// hash must be re-stamped to match or downstream container creation rejects it (see
		// FindAndLoadMetadataFiles). On a cook machine the .ucookmeta sits on disk next to the registry; on a
		// snapshot-import machine it lives only in the Zen store, so materialize it from the same oplog and write
		// the re-stamped copy to disk so the rest of staging finds a hash-consistent registry/metadata pair.
		FString CookedMetaPath = OutputPath.Replace(TEXT("DevelopmentAssetRegistry.bin"), TEXT("CookMetadata.ucookmeta"));
		FPaths::NormalizeFilename(CookedMetaPath);

		UE::Cook::FCookMetadataState MetadataState;
		bool bHaveCookMetadata = false;
		if (FPaths::FileExists(CookedMetaPath))
		{
			bHaveCookMetadata = MetadataState.ReadFromFile(CookedMetaPath);
		}
		else if (!CookDir.IsEmpty())
		{
			FCookedPackageStore PackageStore(CookDir);
			const FString ProjectStorePath = FPaths::Combine(CookDir, TEXT("ue.projectstore"));
			if (PackageStore.LoadProjectStore(*ProjectStorePath).IsOk())
			{
				const FIoChunkId CookMetadataChunkId = PackageStore.GetChunkIdFromFileName(CookedMetaPath);
				if (CookMetadataChunkId.IsValid())
				{
					if (TIoStatusOr<FIoBuffer> ReadResult = PackageStore.ReadChunk(CookMetadataChunkId); ReadResult.IsOk())
					{
						FIoBuffer CookMetadataBuffer = ReadResult.ConsumeValueOrDie();
						FLargeMemoryReader MetadataReader(CookMetadataBuffer.GetData(), CookMetadataBuffer.GetSize());
						bHaveCookMetadata = MetadataState.Serialize(MetadataReader);
					}
				}
			}

			if (!bHaveCookMetadata)
			{
				UE_LOGF(LogUnrealChunkAssigner, Warning,
					"Could not load cook metadata from disk or the Zen store to re-stamp the development asset registry hash; downstream container creation may reject it. [%ls]",
					*CookedMetaPath);
			}
		}

		if (bHaveCookMetadata)
		{
			MetadataState.SetAssociatedDevelopmentAssetRegistryHash(DevArXxHash);
			if (!MetadataState.SaveToFile(CookedMetaPath))
			{
				UE_LOGF(LogUnrealChunkAssigner, Error, "Failed to write updated cook metadata: %ls", *CookedMetaPath);
				return 1;
			}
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
		UE_LOGF(LogUnrealChunkAssigner, Error, "Failed to write asset registry: %ls", *OutputPath);
		return 1;
	}

	UE_LOGF(LogUnrealChunkAssigner, Display, "Updated asset registry: %ls", *OutputPath);
	return 0;
}

int32 UChunkAssignerCommandlet::Main(const FString& CmdLineParams)
{
	FString CookDir;
	if (!FParse::Value(FCommandLine::Get(), TEXT("CookDir="), CookDir))
	{
		UE_LOGF(LogUnrealChunkAssigner, Error, "-CookDir is required");
		return 1;
	}

	FString PlatformName;
	if (!FParse::Value(FCommandLine::Get(), TEXT("Platform="), PlatformName))
	{
		UE_LOGF(LogUnrealChunkAssigner, Error, "-Platform is required");
		return 1;
	}

	// Resolve ITargetPlatform
	ITargetPlatformManagerModule* TPM = GetTargetPlatformManager();
	if (!TPM)
	{
		UE_LOGF(LogUnrealChunkAssigner, Error, "ITargetPlatformManagerModule not available");
		return 1;
	}
	const ITargetPlatform* TargetPlatform = TPM->FindTargetPlatform(PlatformName);
	if (!TargetPlatform)
	{
		UE_LOGF(LogUnrealChunkAssigner, Error, "Unknown platform: %ls", *PlatformName);
		return 1;
	}

	// OplogChunkAssigner that produced the op supplies the Zen project / oplog IDs on the command line. The quotes it puts
	// around them do not survive the launch, and a shard oplog id ends in a parenthesised shard id, which the default
	// separator handling would cut off.
	FString ProjectId;
	FString OplogId;
	if (!FParse::Value(FCommandLine::Get(), TEXT("ProjectId="), ProjectId, /*bShouldStopOnSeparator*/ false) || ProjectId.IsEmpty())
	{
		UE_LOGF(LogUnrealChunkAssigner, Error, "-ProjectId is required (Zen project id for the cook platform)");
		return 1;
	}
	if (!FParse::Value(FCommandLine::Get(), TEXT("OplogId="), OplogId, /*bShouldStopOnSeparator*/ false) || OplogId.IsEmpty())
	{
		UE_LOGF(LogUnrealChunkAssigner, Error, "-OplogId is required (Zen oplog id for the cook platform)");
		return 1;
	}

	// The cook's ue.projectstore names the zenserver holding the oplog; the command line ids say which oplog.
	UE::FZenProjectStoreInfo ProjectStoreInfo;
	TUniquePtr<UE::FZenStoreHttpClient> ZenStoreClient =
		UE::FZenProjectStoreInfo::Load(*FPaths::Combine(CookDir, TEXT("ue.projectstore")), ProjectStoreInfo)
		? ProjectStoreInfo.CreateClient()
		: MakeUnique<UE::FZenStoreHttpClient>();

	TIoStatusOr<UE::IoStore::Private::FChunkAssignment> AssignmentStatus =
		UE::IoStore::Private::FChunkAssignment::FromOplog(*ZenStoreClient, ProjectId, OplogId);
	if (!AssignmentStatus.IsOk())
	{
		UE_LOGF(LogUnrealChunkAssigner, Error,
			"Failed to read chunk assignment from oplog %ls.%ls: %ls",
			*ProjectId, *OplogId, *AssignmentStatus.Status().ToString());
		return 1;
	}

	const UE::IoStore::Private::FChunkAssignment Assignment = AssignmentStatus.ConsumeValueOrDie();
	TMap<FString, TArray<FName>> ChunkPackages = Assignment.ToChunkPackageMap();
	if (ChunkPackages.IsEmpty())
	{
		UE_LOGF(LogUnrealChunkAssigner, Error,
			"No chunk assignments found in oplog %ls.%ls", *ProjectId, *OplogId);
		return 0;
	}

	// Per-package disk size straight from the chunk assignment (i.e. from the oplog). Used to fill AllChunksInfo.csv
	// rows for embedded packages that have no row from the base cook.
	TMap<FName, int64> PackageSizes;
	for (const UE::IoStore::Private::FContainerChunk& Container : Assignment.Containers)
	{
		for (const UE::IoStore::Private::FContainerChunkFile& File : Container.Files)
		{
			if (!File.PackageName.IsEmpty())
			{
				int64& Size = PackageSizes.FindOrAdd(FName(*File.PackageName));
				Size = FMath::Max(Size, static_cast<int64>(File.Size));
			}
		}
	}

	// Named pak chunks support
	TMap<FString, int32> NamedChunkNameToId;
	if (UAssetManager* AssetManager = UAssetManager::GetIfInitialized())
	{
		TMap<int32, FString> ChunkIdToName;
		AssetManager->GetPakChunkIdToStringMapping(TargetPlatform->IniPlatformName(), ChunkIdToName);
		for (const TPair<int32, FString>& Pair : ChunkIdToName)
		{
			NamedChunkNameToId.Add(Pair.Value, Pair.Key);
		}
	}

	const TMap<FName, TArray<int32>> PackageChunks = BuildPackageToChunkMap(ChunkPackages, NamedChunkNameToId);

	FString AssetRegistryFile;
	if (FParse::Value(FCommandLine::Get(), TEXT("AssetRegistryFile="), AssetRegistryFile))
	{
		FString OutputFile = AssetRegistryFile;
		FParse::Value(FCommandLine::Get(), TEXT("AssetRegistryOutputFile="), OutputFile);

		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		FAssetRegistrySerializationOptions SaveOptions;
		AssetRegistry.InitializeSerializationOptions(SaveOptions, TargetPlatform, UE::AssetRegistry::ESerializationTarget::ForGame);
		SaveOptions.bSerializeAssetRegistry = true;

		if (int32 Ret = UpdateAssetRegistry(AssetRegistryFile, OutputFile, CookDir, false, SaveOptions, PackageChunks))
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

		if (int32 Ret = UpdateAssetRegistry(DevAssetRegistryFile, OutputFile, CookDir, true, DevSaveOptions, PackageChunks))
		{
			return Ret;
		}

		// AllChunksInfo.csv sits next to the development asset registry. Update it from disk or the Zen
		// store (see LoadAllChunksInfoCsv) when present; it is optional, so a miss is silently skipped.
		const FString AllChunksInfoFile = FPaths::Combine(FPaths::GetPath(DevAssetRegistryFile), TEXT("AllChunksInfo.csv"));
		if (int32 Ret = UpdateAllChunksInfoCsv(AllChunksInfoFile, CookDir, *ZenStoreClient, ProjectId, OplogId, PackageSizes, PackageChunks))
		{
			return Ret;
		}
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("GenerateLocalization")))
	{
		// In-editor the game config is fully loaded; read the same GGameIni the settings CDO reads from so the
		// values (and thus the output) match the previous CDO-based path exactly.
		const FConfigFile* GameConfig = GConfig ? GConfig->FindConfigFile(GGameIni) : nullptr;
		if (!GameConfig)
		{
			UE_LOGF(LogUnrealChunkAssigner, Error, "Game config (%ls) is not loaded; cannot generate localization by chunk.", *GGameIni);
			return 1;
		}
		if (int32 Ret = UE::LocalizationChunking::GenerateLocalizationByChunk(CookDir, FApp::GetProjectName(), ChunkPackages, NamedChunkNameToId, *GameConfig))
		{
			return Ret;
		}
	}

	return 0;
}
