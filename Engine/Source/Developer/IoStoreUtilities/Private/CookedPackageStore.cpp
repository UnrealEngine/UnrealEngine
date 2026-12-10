// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookedPackageStore.h"

#include "AssetRegistry/AssetRegistryState.h"
#include "CookMetadataFiles.h"
#include "HAL/FileManager.h"
#include "IO/IoHash.h"
#include "IO/IoStore.h"
#include "IoStoreUtilitiesCore.h"
#include "Logging/StructuredLog.h"
#include "Memory/MemoryView.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryValidation.h"
#include "ZenStoreHttpClient.h"

#define COOKEDPACKAGESTORE_CPU_SCOPE(NAME) TRACE_CPUPROFILER_EVENT_SCOPE(CookedPackageStore##NAME);

FCookedPackageStore::FCookedPackageStore(
	FStringView InCookedDir,
	TConstArrayView<FUtf8String> InInlineAttachmentKeysToRetain,
	TConstArrayView<FUtf8String> InOpKeysToRetain)
	: CookedDir(InCookedDir)
{
	for (const FUtf8String& Key : InInlineAttachmentKeysToRetain)
	{
		RetainedInlineAttachments.FindOrAdd(Key);
	}
	for (const FUtf8String& Key : InOpKeysToRetain)
	{
		RetainedOps.FindOrAdd(Key);
	}
}

FIoStatus FCookedPackageStore::LoadManifest(const TCHAR* ManifestFilename, FCbObject* OutLoadedOplog)
{
	if (OutLoadedOplog)
	{
		*OutLoadedOplog = FCbObject();
	}
	COOKEDPACKAGESTORE_CPU_SCOPE(LoadCookedPackageStoreManifest);
	double StartTime = FPlatformTime::Seconds();

	TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileReader(ManifestFilename));
	if (!Ar)
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}
	FCbObject ManifestObject = LoadCompactBinary(*Ar).AsObject();
	FCbObject OplogObject;
	if (FCbFieldView ZenServerField = ManifestObject["zenserver"])
	{
		FString ProjectId = FString(ZenServerField["projectid"].AsString());
		FString OplogId = FString(ZenServerField["oplogid"].AsString());

		UE::Zen::FServiceSettings ZenServiceSettings;
		if (ZenServiceSettings.ReadFromCompactBinary(ZenServerField["settings"]))
		{
			ZenStoreClient = MakeUnique<UE::FZenStoreHttpClient>(MoveTemp(ZenServiceSettings));
		}
		else
		{
			ZenStoreClient = MakeUnique<UE::FZenStoreHttpClient>();
		}
		ZenStoreClient->InitializeReadOnly(ProjectId, OplogId);

		COOKEDPACKAGESTORE_CPU_SCOPE(FetchOplog);
		TIoStatusOr<FCbObject> OplogStatus = ZenStoreClient->GetOplog().Get();
		if (!OplogStatus.IsOk())
		{
			return OplogStatus.Status();
		}
		OplogObject = OplogStatus.ConsumeValueOrDie();
		
	}
	else
	{
		OplogObject = ManifestObject["oplog"].AsObject();
	}
	UE_LOGF(LogIoStore, Display, "Fetched %lld oplog items from %ls in %.2lf seconds",
		OplogObject["entries"].AsArrayView().Num(),
		HasZenStoreClient() ? TEXT("Zen") : TEXT("Manifest"),
		FPlatformTime::Seconds() - StartTime);

	ParseOplog(OplogObject);
	TryLoadChunkAssignment(OplogObject);
	TryLoadReferencesOfUncooked(OplogObject);
	TryLoadRetainedOps(OplogObject);
	LoadChunkHashes();
	if (OutLoadedOplog)
	{
		*OutLoadedOplog = MoveTemp(OplogObject);
	}

	return FIoStatus::Ok;
}

FIoStatus FCookedPackageStore::LoadProjectStore(const TCHAR* ProjectStoreFilename, FCbObject* OutLoadedOplog)
{
	if (OutLoadedOplog)
	{
		*OutLoadedOplog = FCbObject();
	}
	COOKEDPACKAGESTORE_CPU_SCOPE(LoadCookedProjectStore);
	double StartTime = FPlatformTime::Seconds();

	UE::FZenProjectStoreInfo ProjectStoreInfo;
	if (!UE::FZenProjectStoreInfo::Load(ProjectStoreFilename, ProjectStoreInfo))
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}

	ZenStoreClient = ProjectStoreInfo.CreateClient();
	ZenStoreClient->InitializeReadOnly(ProjectStoreInfo.ProjectId, ProjectStoreInfo.OplogId);

	COOKEDPACKAGESTORE_CPU_SCOPE(FetchOplog);
	TIoStatusOr<FCbObject> OplogStatus = ZenStoreClient->GetOplog().Get();
	if (!OplogStatus.IsOk())
	{
		return OplogStatus.Status();
	}
	FCbObject OplogObject = OplogStatus.ConsumeValueOrDie();

	UE_LOGF(LogIoStore, Display, "Fetched %lld oplog items from Zen in %.2lf seconds",
		OplogObject["entries"].AsArrayView().Num(),
		FPlatformTime::Seconds() - StartTime);

	ParseOplog(OplogObject);
	TryLoadChunkAssignment(OplogObject);
	TryLoadReferencesOfUncooked(OplogObject);
	TryLoadRetainedOps(OplogObject);
	LoadChunkHashes();
	if (OutLoadedOplog)
	{
		*OutLoadedOplog = MoveTemp(OplogObject);
	}

	return FIoStatus::Ok;
}

void FCookedPackageStore::ParseOplog(FCbObject& OplogObject)
{
	COOKEDPACKAGESTORE_CPU_SCOPE(ParseOplog);
	double StartTime = FPlatformTime::Seconds();

	const FCbArrayView EntriesArray = OplogObject["entries"].AsArrayView();
	const int32 EstimatedChunksCount = 3 * EntriesArray.Num(); //PackageData+BulkData+OptionalBulkData
	ChunkInfoMap.Reserve(EstimatedChunksCount);
	FilenameToChunkIdMap.Reserve(EstimatedChunksCount);
	PackageIdToEntry.Reserve(EntriesArray.Num());
	for (FCbFieldView& OplogEntry : EntriesArray)
	{
		FCbObjectView OplogObj = OplogEntry.AsObjectView();
		FPackageStoreEntryResource PackageStoreEntry = FPackageStoreEntryResource::FromCbObject(OplogObj["packagestoreentry"].AsObjectView());

		auto AddChunksFromOplog = [this, &OplogEntry, &PackageStoreEntry](const char* Field)
		{
			for (FCbFieldView& ChunkEntry : OplogEntry[Field].AsArrayView())
			{
				FCbObjectView ChunkObj = ChunkEntry.AsObjectView();
				FIoChunkId ChunkId;
				ChunkId.Set(ChunkObj["id"].AsObjectId().GetView());
				if (ChunkId.IsValid())
				{
					FChunkInfo& ChunkInfo = ChunkInfoMap.Add(ChunkId);
					ChunkInfo.ChunkId = ChunkId;
					ChunkInfo.PackageName = PackageStoreEntry.PackageName;
					if (ChunkObj["filename"])
					{
						TStringBuilder<1024> RelativeFilename;
						RelativeFilename.Append(ChunkObj["filename"].AsString());
						ChunkInfo.RelativeFileName = RelativeFilename;
						TStringBuilder<1024> PathBuilder;
						FPathViews::AppendPath(PathBuilder, CookedDir);
						FPathViews::AppendPath(PathBuilder, RelativeFilename);
						FPathViews::NormalizeFilename(PathBuilder);
						FilenameToChunkIdMap.Add(*PathBuilder, ChunkId);
					}
					else if (ChunkObj["clientpath"])
					{
						TStringBuilder<1024> RelativeFilename;
						FUtf8StringView ClientPathView = ChunkObj["clientpath"].AsString();
						if (ClientPathView.StartsWith("/{project}/"))
						{
							if (!FPaths::IsProjectFilePathSet())
							{
								RelativeFilename.Append(ClientPathView);
								UE_LOGF(LogIoStore, Warning, "Project relative path could not be remapped because project file path is unset (possibly due to not specifying uproject path as first argument). %ls", RelativeFilename.ToString());
							}
							else
							{
								RelativeFilename.Append(FPathViews::GetBaseFilename(FPaths::GetProjectFilePath()));
								RelativeFilename.AppendChar('/');
								RelativeFilename.Append(ClientPathView.RightChop(11));
							}
						}
						else if (ClientPathView.StartsWith("/{engine}/"))
						{
							RelativeFilename.Append(TEXT("Engine/"));
							RelativeFilename.Append(ClientPathView.RightChop(10));
						}
						else
						{
							RelativeFilename.Append(ClientPathView);
						}
						ChunkInfo.RelativeFileName = RelativeFilename;
						TStringBuilder<1024> PathBuilder;
						FPathViews::AppendPath(PathBuilder, CookedDir);
						FPathViews::AppendPath(PathBuilder, RelativeFilename);
						FPathViews::NormalizeFilename(PathBuilder);
						FilenameToChunkIdMap.Add(*PathBuilder, ChunkId);
					}

					const FCbArrayView RegionsArray = ChunkObj["fileregions"].AsArrayView();
					ChunkInfo.FileRegions.Reserve(RegionsArray.Num());
					for (FCbFieldView RegionObj : RegionsArray)
					{
						FFileRegion& Region = ChunkInfo.FileRegions.AddDefaulted_GetRef();
						FFileRegion::LoadFromCompactBinary(RegionObj, Region);
					}
				}
			}
		};

		AddChunksFromOplog("packagedata");
		AddChunksFromOplog("bulkdata");
		AddChunksFromOplog("files");

		for (TPair<FUtf8String, TMap<FPackageId, FCbObject>>& KeyAndAttachments : RetainedInlineAttachments)
		{
			if (FCbFieldView Field = OplogObj[KeyAndAttachments.Key])
			{
				KeyAndAttachments.Value.Add(PackageStoreEntry.GetPackageId(), FCbObject::Clone(Field.AsObjectView()));
			}
		}

		PackageIdToEntry.Add(PackageStoreEntry.GetPackageId(), MoveTemp(PackageStoreEntry));
	}

	UE_LOGF(LogIoStore, Display, "Parsed %lld oplog items %.2lf seconds, %d chunks",
		EntriesArray.Num(),
		FPlatformTime::Seconds() - StartTime,
		ChunkInfoMap.Num());
}

FIoStatus FCookedPackageStore::LoadChunkHashes()
{
	COOKEDPACKAGESTORE_CPU_SCOPE(LoadChunkHashes);
	double StartLoadTime = FPlatformTime::Seconds();
	double StartUpdateTime = StartLoadTime;

	uint32 LoadedHashCount = 0;
	uint32 UpdatedHashCount = 0;

	if (HasZenStoreClient())
	{
		FCbObject ChunksObj;
		{
			COOKEDPACKAGESTORE_CPU_SCOPE(GetChunkInfos);
			TIoStatusOr<FCbObject> Chunks = ZenStoreClient->GetChunkInfos().Get();
			if (!Chunks.IsOk())
			{
				return Chunks.Status();
			}
			ChunksObj = Chunks.ConsumeValueOrDie();
		}

		StartUpdateTime = FPlatformTime::Seconds();

		COOKEDPACKAGESTORE_CPU_SCOPE(ParseChunkInfos);
		for (FCbField& ChunkEntry : ChunksObj["chunkinfos"])
		{
			FCbObject ChunkObj = ChunkEntry.AsObject();
			FIoChunkId ChunkId;
			if (!LoadFromCompactBinary(ChunkObj["id"], ChunkId))
			{
				UE_LOGF(LogIoStore, Warning, "Received invalid chunk id, skipping.");
				continue;
			}
			if (FChunkInfo* FindChunkInfo = ChunkInfoMap.Find(ChunkId); FindChunkInfo != nullptr)
			{
				FindChunkInfo->ChunkHash = ChunkObj["rawhash"].AsHash();
				FindChunkInfo->ChunkSize = ChunkObj["rawsize"].AsUInt64();
				++UpdatedHashCount;
			}
			++LoadedHashCount;
		}
	}
	else
	{
		FAssetRegistryState AssetRegistry;
		if (FindAndLoadMetadataFiles(this, CookedDir, ECookMetadataFiles::None, AssetRegistry, nullptr, nullptr, nullptr) == ECookMetadataFiles::None)
		{
			return FIoStatus(EIoErrorCode::NotFound);
		}

		StartUpdateTime = FPlatformTime::Seconds();

		const TMap<FName, const FAssetPackageData*>& Packages = AssetRegistry.GetAssetPackageDataMap();
		for (auto PackageIter : Packages)
		{
			for (const TPair<FIoChunkId, FIoHash>& HashIter : PackageIter.Value->ChunkHashes)
			{
				// For the moment, only bulk data types are added to the asset registry - gate here so that
				// we remember to verify all the hashes match when they eventually get added during cook.
				if (HashIter.Key.GetChunkType() == EIoChunkType::BulkData ||
					HashIter.Key.GetChunkType() == EIoChunkType::OptionalBulkData)
				{
					if (FChunkInfo* FindChunkInfo = ChunkInfoMap.Find(HashIter.Key); FindChunkInfo != nullptr)
					{
						FindChunkInfo->ChunkHash = HashIter.Value;
						++UpdatedHashCount;
					}
					++LoadedHashCount;
				}
			}
		}
	}

	UE_LOGF(LogIoStore, Display, "Loaded %u chunk hashes from %ls in %.2lf seconds, %d hashes updated in %.2lf seconds",
		LoadedHashCount,
		HasZenStoreClient() ? TEXT("Zen") : TEXT("AssetRegistry"),
		StartUpdateTime - StartLoadTime,
		UpdatedHashCount,
		FPlatformTime::Seconds() - StartUpdateTime);

	return FIoStatus::Ok;
}

FIoChunkId FCookedPackageStore::GetChunkIdFromFileName(const FString& Filename) const
{
	return FilenameToChunkIdMap.FindRef(Filename);
}

const FCookedPackageStore::FChunkInfo* FCookedPackageStore::GetChunkInfoFromChunkId(const FIoChunkId& ChunkId) const
{
	return ChunkInfoMap.Find(ChunkId);
}

const FCookedPackageStore::FChunkInfo* FCookedPackageStore::GetChunkInfoFromFileName(const FString& Filename) const
{
	FIoChunkId ChunkId = GetChunkIdFromFileName(Filename);
	return ChunkInfoMap.Find(ChunkId);
}

FString FCookedPackageStore::GetRelativeFilenameFromChunkId(const FIoChunkId& ChunkId) const
{
	const FChunkInfo* FindChunkInfo = ChunkInfoMap.Find(ChunkId);
	if (!FindChunkInfo)
	{
		return FString();
	}
	return FindChunkInfo->RelativeFileName;
}

FName FCookedPackageStore::GetPackageNameFromChunkId(const FIoChunkId& ChunkId) const
{
	const FChunkInfo* FindChunkInfo = ChunkInfoMap.Find(ChunkId);
	if (!FindChunkInfo)
	{
		return NAME_None;
	}
	return FindChunkInfo->PackageName;
}

FName FCookedPackageStore::GetPackageNameFromFileName(const FString& Filename) const
{
	FIoChunkId ChunkId = GetChunkIdFromFileName(Filename);
	return GetPackageNameFromChunkId(ChunkId);
}

const FPackageStoreEntryResource* FCookedPackageStore::GetPackageStoreEntry(FPackageId PackageId) const
{
	return PackageIdToEntry.Find(PackageId);
}

void FCookedPackageStore::TrimReferencesOfUncooked(const TArray<UE::IoStore::Private::FCookedPackage*>& Packages) const
{
	using namespace UE::IoStore::Private;

	COOKEDPACKAGESTORE_CPU_SCOPE(TrimReferencesOfUncooked);

	if (!bReferencesOfUncookedValid)
	{
		// Without the cook's list we cannot tell which soft references point at packages the cook left out. Those
		// resolve to null at runtime, and an on-demand install that follows soft references may report them as missing.
		int64 SoftReferenceCount = 0;
		for (const FCookedPackage* Package : Packages)
		{
			SoftReferenceCount += Package->PackageStoreEntry.SoftPackageReferences.Num();
		}
		if (SoftReferenceCount > 0)
		{
			UE_LOGF(LogIoStore, Warning,
				"%lld soft package reference(s) are being staged without the cook's list of the packages it left out "
				"(Cook.ReferencesOfUncooked is missing or invalid), so references to packages that are not in this build "
				"cannot be trimmed. The cook writes a valid list only when the Cook Imports Checker runs (e.g. not disabled "
				"via -Cook.ImportsChecker=false), only for the first platform when one cook process "
				"cooks several platforms, and for a DLC cook only when the base game's AssetRegistry is available. Recook "
				"this platform under those conditions, or stage with -SkipTrimReferencesOfUncooked to skip trimming "
				"deliberately.",
				SoftReferenceCount);
		}
		return;
	}

	int32 RemovedCount = 0;
	for (FCookedPackage* Package : Packages)
	{
		const TSet<FPackageId>* UncookedPackageIds = ReferencesOfUncooked.Find(Package->GlobalPackageId);
		if (!UncookedPackageIds)
		{
			continue;
		}

		RemovedCount += Package->PackageStoreEntry.SoftPackageReferences.RemoveAll(
			[UncookedPackageIds](const FPackageId& SoftPackageId)
			{
				return UncookedPackageIds->Contains(SoftPackageId);
			});
	}

	UE_LOGF(LogIoStore, Display, "Trimmed %d soft package reference(s) to uncooked packages", RemovedCount);
}

const TMap<FPackageId, FCbObject>* FCookedPackageStore::FindOplogAttachments(FUtf8StringView Key) const
{
	return RetainedInlineAttachments.FindByHash(GetTypeHash(Key), Key);
}

const FCbObject* FCookedPackageStore::FindOplogOp(FUtf8StringView Key) const
{
	return RetainedOps.FindByHash(GetTypeHash(Key), Key);
}

bool FCookedPackageStore::HasZenStoreClient() const
{
	return ZenStoreClient.IsValid();
}

UE::FZenStoreHttpClient* FCookedPackageStore::GetZenStoreClient()
{
	return ZenStoreClient.Get();
}

bool FCookedPackageStore::HasChunkAssignment() const
{
	return ChunkAssignment.IsSet();
}

const UE::IoStore::Private::FChunkAssignment* FCookedPackageStore::GetChunkAssignment() const
{
	return ChunkAssignment.IsSet() ? &ChunkAssignment.GetValue() : nullptr;
}

const FString& FCookedPackageStore::GetMetadataFilesDir()
{
	// Performance note: we search multiple times if the directory is not found. But lack of the Metadata directory
	// is a fatal error case, or a Zen cook whose CookDir is nearly empty, so this performance cost is not important.
	if (MetadataFilesDir.IsEmpty())
	{
		MetadataFilesDir = FindMetadataFilesDir(CookedDir);
	}
	return MetadataFilesDir;
}

void FCookedPackageStore::TryLoadChunkAssignment(const FCbObject& OplogObject)
{
	// ChunkAssignment ingest requires the Zen client to fetch the op's attachment. Bare-oplog
	// manifests (LoadManifest variant without zenserver) skip silently — there is no client
	// to talk to and no chunk-assignment expected for that flow.
	if (!ZenStoreClient.IsValid())
	{
		return;
	}

	TIoStatusOr<UE::IoStore::Private::FChunkAssignment> AssignmentStatus =
		UE::IoStore::Private::FChunkAssignment::ParseFromOplog(OplogObject, *ZenStoreClient);

	if (AssignmentStatus.IsOk())
	{
		ChunkAssignment.Emplace(AssignmentStatus.ConsumeValueOrDie());
		return;
	}

	const FIoStatus Status = AssignmentStatus.Status();
	if (Status.GetErrorCode() == EIoErrorCode::NotFound)
	{
		// Absent ChunkAssignment op is normal — most oplogs don't carry one.
		return;
	}

	UE_LOGF(LogIoStore, Warning,
		"ChunkAssignment present in oplog but failed to load: %ls",
		*Status.ToString());
}

constexpr FUtf8StringView ReferencesOfUncookedOpName = UTF8TEXTVIEW("Cook.ReferencesOfUncooked");

void FCookedPackageStore::TryLoadReferencesOfUncooked(const FCbObject& OplogObject)
{
	if (!ZenStoreClient.IsValid())
	{
		TryLoadReferencesOfUncookedFromMetadataFile();
		return;
	}

	// NOTE: see FCookDirector::WriteReferencesOfUncooked
	FIoHash AttachmentHash = FIoHash::Zero;
	for (FCbFieldView EntryField : OplogObject["entries"].AsArrayView())
	{
		FCbObjectView EntryObj = EntryField.AsObjectView();
		if (EntryObj["key"].AsString() == ReferencesOfUncookedOpName)
		{
			FCbFieldView ValueField = EntryObj["value"];
			if (ValueField.IsBinaryAttachment() || ValueField.IsHash())
			{
				AttachmentHash = ValueField.AsHash();
			}
			break;
		}
	}

	if (AttachmentHash.IsZero())
	{
		return;
	}

	FIoBuffer AttachmentBuffer;
	if (TIoStatusOr<FIoBuffer> Status = ZenStoreClient->ReadChunk(AttachmentHash); Status.IsOk())
	{
		AttachmentBuffer = Status.ConsumeValueOrDie();
	}
	else
	{
		UE_LOGFMT(LogIoStore, Error, "Failed to read attachment '{OpName}', reason: {Reason}",
			ReferencesOfUncookedOpName, *Status.Status().ToString());
		return;
	}

	FCbObject Op(FSharedBuffer::MakeView(AttachmentBuffer.GetData(), AttachmentBuffer.GetSize()));
	LoadReferencesOfUncooked(Op);
}

void FCookedPackageStore::TryLoadReferencesOfUncookedFromMetadataFile()
{
	// Loose cooks do not have an oplog to store the op in, so the cooker writes the op's object to a file in the
	// Metadata folder.
	// NOTE: see FCookDirector::WriteReferencesOfUncooked
	const FString& MetadataDir = GetMetadataFilesDir();
	if (MetadataDir.IsEmpty())
	{
		UE_LOGF(LogIoStore, Display, "No Metadata folder found in %ls; skipping ReferencesOfUncooked.", *CookedDir);
		return;
	}
	const FString Filename = MetadataDir / TEXT("Cook.ReferencesOfUncooked.cb");
	if (!IFileManager::Get().FileExists(*Filename))
	{
		UE_LOGF(LogIoStore, Display, "No ReferencesOfUncooked file found at %ls.", *Filename);
		return;
	}

	TArray64<uint8> FileData;
	if (!FFileHelper::LoadFileToArray(FileData, *Filename))
	{
		UE_LOGF(LogIoStore, Error, "Failed to read %ls.", *Filename);
		return;
	}
	if (ValidateCompactBinary(MakeMemoryView(FileData), ECbValidateMode::Default) != ECbValidateError::None)
	{
		UE_LOGF(LogIoStore, Error, "Failed to read %ls: invalid compact binary.", *Filename);
		return;
	}
	FCbFieldView RootField(FileData.GetData());
	if (!RootField.IsObject())
	{
		UE_LOGF(LogIoStore, Error, "Failed to read %ls: root field is not an object.", *Filename);
		return;
	}

	UE_LOGF(LogIoStore, Display, "Using ReferencesOfUncooked file %ls.", *Filename);
	LoadReferencesOfUncooked(RootField.AsObjectView());
}

void FCookedPackageStore::TryLoadRetainedOps(const FCbObject& OplogObject)
{
	if (RetainedOps.IsEmpty() || !ZenStoreClient.IsValid())
	{
		return;
	}

	// Schema's write-side counterpart is FZenStoreWriter::AppendOp
	for (FCbFieldView EntryField : OplogObject["entries"].AsArrayView())
	{
		FCbObjectView EntryObj = EntryField.AsObjectView();
		const FUtf8StringView Key = EntryObj["key"].AsString();
		FCbObject* Op = RetainedOps.FindByHash(GetTypeHash(Key), Key);
		if (Op == nullptr)
		{
			continue;
		}

		FCbFieldView ValueField = EntryObj["value"];
		if (!ValueField.IsBinaryAttachment() && !ValueField.IsHash())
		{
			UE_LOGF(LogIoStore, Error, "Op '%ls' has no attachment.", *WriteToString<64>(Key));
			continue;
		}

		TIoStatusOr<FIoBuffer> Status = ZenStoreClient->ReadChunk(ValueField.AsHash());
		if (!Status.IsOk())
		{
			UE_LOGF(LogIoStore, Error, "Failed to read attachment of op '%ls', reason: %ls",
				*WriteToString<64>(Key), *Status.Status().ToString());
			continue;
		}

		const FIoBuffer Buffer = Status.ConsumeValueOrDie();
		const FMemoryView View = Buffer.GetView();
		if (ValidateCompactBinary(View, ECbValidateMode::Default) != ECbValidateError::None
			|| !FCbFieldView(View.GetData()).IsObject())
		{
			UE_LOGF(LogIoStore, Error, "Attachment of op '%ls' is not CB.", *WriteToString<64>(Key));
			continue;
		}

		*Op = FCbObject(FSharedBuffer::Clone(View));
		UE_LOGF(LogIoStore, Log, "Loaded op '%ls' (%llu bytes).", *WriteToString<64>(Key), View.GetSize());
	}
}

void FCookedPackageStore::LoadReferencesOfUncooked(FCbObjectView Op)
{
	const int32 Version = Op["Version"].AsInt32();
	const bool bValid	= Op["IsValid"].AsBool();

	if (bValid == false)
	{
		UE_LOGFMT(LogIoStore, Log, "'Skipping {OpName}' since it is marked as invalid", ReferencesOfUncookedOpName);
		return;
	}

	UE_LOGFMT(LogIoStore, Log, "Loading op '{OpName}', Version={Version}", ReferencesOfUncookedOpName, Version);
	bReferencesOfUncookedValid = true;
	FCbArrayView Entries = Op["ReferencesOfUncooked"].AsArrayView();
	for (FCbFieldView Entry : Entries)
	{
		const FPackageId Source = FPackageId::FromName(FName(Entry["Source"].AsString()));
		const FPackageId Target = FPackageId::FromName(FName(Entry["Target"].AsString()));
		ReferencesOfUncooked.FindOrAdd(Source).Add(Target);
	}
}

TIoStatusOr<FIoBuffer> FCookedPackageStore::ReadChunk(const FIoChunkId& ChunkId)
{
	FIoReadOptions ReadOptions;
	return ZenStoreClient->ReadChunk(ChunkId, ReadOptions.GetOffset(), ReadOptions.GetSize());
}

UE::Tasks::FTask FCookedPackageStore::ReadChunkAsync(const FIoChunkId& ChunkId, TFunction<void(TIoStatusOr<FIoBuffer>)>&& Callback)
{
	return UE::Tasks::Launch(TEXT("ReadChunkAsync"), [this, ChunkId, Callback = MoveTemp(Callback)]()
	{
		FIoReadOptions ReadOptions;
		Callback(ZenStoreClient->ReadChunk(ChunkId, ReadOptions.GetOffset(), ReadOptions.GetSize()));
	}, UE::Tasks::ETaskPriority::Normal);
}
