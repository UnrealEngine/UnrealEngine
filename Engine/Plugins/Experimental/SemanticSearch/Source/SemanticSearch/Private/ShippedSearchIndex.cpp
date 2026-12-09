// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShippedSearchIndex.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "HybridSearchIndex.h"
#include "ISemanticSearchModule.h"
#include "SemanticSearchIndexing.h"
#include "SemanticSearchModule.h"

#include "Containers/Map.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/ScopeRWLock.h"
#include "Templates/SharedPointer.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tasks/Task.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/SoftObjectPath.h"

namespace UE::SemanticSearch::Private
{

static constexpr uint32 ShippedIndexMagic = 0x58495353; // "SSIX"
static constexpr uint32 ShippedIndexVersion = 1;

static void SerializeHeader(FArchive& Ar, FShippedIndexHeader& Header)
{
	Ar << Header.CodebookHash;
	Ar << Header.Dimension;
	Ar << Header.CodeSize;
	Ar << Header.ProviderConfigHash;
}

static void SerializeRecord(FArchive& Ar, FShippedIndexRecord& Record)
{
	Ar << Record.ObjectPath;
	Ar << Record.Codes;
	Ar << Record.Caption;
	Ar << Record.Keywords;
}

/** Where the records the last load added are in the file, by asset index ID. */
struct FShippedCaptionLookup
{
	FString Path;
	TMap<int64, FShippedIndexRecordRange> RecordRanges;
};

static FRWLock GShippedCaptionLookupLock;
static TSharedPtr<const FShippedCaptionLookup, ESPMode::ThreadSafe> GShippedCaptionLookup;

static void SetShippedCaptionLookup(TSharedPtr<const FShippedCaptionLookup, ESPMode::ThreadSafe> Lookup)
{
	FWriteScopeLock Lock(GShippedCaptionLookupLock);
	GShippedCaptionLookup = MoveTemp(Lookup);
}

FString GetShippedIndexPath()
{
	return FPaths::ProjectConfigDir() / TEXT("SemanticSearch") / TEXT("ShippedSearchIndex.bin");
}

bool WriteShippedIndex(const FString& Path, const FShippedIndexHeader& Header, TConstArrayView<FShippedIndexRecord> Records)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, /*bIsPersistent=*/true);

	uint32 Magic = ShippedIndexMagic;
	uint32 Version = ShippedIndexVersion;
	Writer << Magic;
	Writer << Version;

	FShippedIndexHeader HeaderCopy = Header;
	SerializeHeader(Writer, HeaderCopy);

	int32 RecordCount = Records.Num();
	Writer << RecordCount;
	for (const FShippedIndexRecord& Record : Records)
	{
		SerializeRecord(Writer, const_cast<FShippedIndexRecord&>(Record));
	}

	// The file is checked in, so it is read-only in a synced workspace until the submit step opens it.
	return FFileHelper::SaveArrayToFile(Bytes, *Path, &IFileManager::Get(), FILEWRITE_EvenIfReadOnly);
}

bool ReadShippedIndex(const FString& Path, FShippedIndexHeader& OutHeader, TArray<FShippedIndexRecord>& OutRecords,
	TArray<FShippedIndexRecordRange>* OutRecordRanges)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent))
	{
		return false;
	}

	FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);

	uint32 Magic = 0;
	uint32 Version = 0;
	Reader << Magic;
	Reader << Version;
	if (Magic != ShippedIndexMagic || Version != ShippedIndexVersion)
	{
		UE_LOGF(LogSemanticSearch, Warning, "Shipped index %ls has an unknown format (magic=0x%08x, version=%u)", *Path, Magic, Version);
		return false;
	}

	SerializeHeader(Reader, OutHeader);

	// Every record serializes at least four 32-bit lengths, which bounds the count by the bytes left
	static constexpr int64 MinRecordBytes = 4 * sizeof(int32);
	int32 RecordCount = 0;
	Reader << RecordCount;
	if (Reader.IsError() || RecordCount < 0 || RecordCount > (Reader.TotalSize() - Reader.Tell()) / MinRecordBytes)
	{
		UE_LOGF(LogSemanticSearch, Warning, "Shipped index %ls has a corrupt header", *Path);
		return false;
	}

	OutRecords.SetNum(RecordCount);
	if (OutRecordRanges)
	{
		OutRecordRanges->SetNum(RecordCount);
	}
	for (int32 RecordIndex = 0; RecordIndex < RecordCount; ++RecordIndex)
	{
		const int64 RecordStart = Reader.Tell();
		SerializeRecord(Reader, OutRecords[RecordIndex]);
		if (Reader.IsError())
		{
			UE_LOGF(LogSemanticSearch, Warning, "Shipped index %ls is truncated or corrupt", *Path);
			OutRecords.Reset();
			if (OutRecordRanges)
			{
				OutRecordRanges->Reset();
			}
			return false;
		}
		if (OutRecordRanges)
		{
			(*OutRecordRanges)[RecordIndex] = { RecordStart, static_cast<int32>(Reader.Tell() - RecordStart) };
		}
	}
	return true;
}

void OrderLikePreviousIndex(TConstArrayView<FShippedIndexRecord> Previous, TArray<FShippedIndexRecord>& InOutRecords)
{
	TMap<FString, int32> PreviousPositions;
	PreviousPositions.Reserve(Previous.Num());
	for (int32 Index = 0; Index < Previous.Num(); ++Index)
	{
		PreviousPositions.Add(Previous[Index].ObjectPath, Index);
	}

	InOutRecords.Sort([&PreviousPositions](const FShippedIndexRecord& A, const FShippedIndexRecord& B)
		{
			const int32* PositionA = PreviousPositions.Find(A.ObjectPath);
			const int32* PositionB = PreviousPositions.Find(B.ObjectPath);
			if (PositionA && PositionB)
			{
				return *PositionA < *PositionB;
			}
			if (PositionA || PositionB)
			{
				return PositionA != nullptr;
			}
			return A.ObjectPath.Compare(B.ObjectPath, ESearchCase::CaseSensitive) < 0;
		});
}

static void AddShippedIndex(int32 ExpectedDimension)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AddShippedIndex);

	// Captions come only from records this load adds
	SetShippedCaptionLookup(nullptr);

	const FString Path = GetShippedIndexPath();
	if (!FPaths::FileExists(Path))
	{
		UE_LOGF(LogSemanticSearch, Log, "No shipped index at %ls", *Path);
		return;
	}

	FShippedIndexHeader Header;
	TArray<FShippedIndexRecord> Records;
	TArray<FShippedIndexRecordRange> RecordRanges;
	if (!ReadShippedIndex(Path, Header, Records, &RecordRanges))
	{
		return;
	}

	FHybridSearchIndex& Index = FHybridSearchIndex::Get();
	const FIoHash CodebookHash = Index.GetCachedCodebookHash();
	if (Header.CodebookHash != CodebookHash || Header.Dimension != ExpectedDimension)
	{
		UE_LOGF(LogSemanticSearch, Warning,
			"Ignoring shipped index %ls: it was built for codebook %ls with dimension %d, but the live index uses codebook %ls with dimension %d",
			*Path, *LexToString(Header.CodebookHash), Header.Dimension, *LexToString(CodebookHash), ExpectedDimension);
		return;
	}
	if (Header.CodeSize <= 0)
	{
		UE_LOGF(LogSemanticSearch, Warning, "Ignoring shipped index %ls: invalid code size %d", *Path, Header.CodeSize);
		return;
	}

	TSharedRef<FShippedCaptionLookup, ESPMode::ThreadSafe> CaptionLookup = MakeShared<FShippedCaptionLookup, ESPMode::ThreadSafe>();
	CaptionLookup->Path = Path;
	CaptionLookup->RecordRanges.Reserve(Records.Num());

	// Records for an index that replaces this one (e.g. after a provider change) are dropped by the index
	const uint32 IndexId = Index.GetIndexId();

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

	int32 NumMissing = 0;
	int32 NumMalformed = 0;
	TSet<int64> AddedIDs;
	AddedIDs.Reserve(Records.Num());
	// Bounds how long one batch holds the index worker between searches.
	constexpr int32 MaxBatchRecords = 1024;
	TArray<FQuantizedAssetRecord> Batch;
	Batch.Reserve(MaxBatchRecords);
	for (int32 RecordIndex = 0; RecordIndex < Records.Num(); ++RecordIndex)
	{
		FShippedIndexRecord& Record = Records[RecordIndex];
		if (IsEngineExitRequested() || !ISemanticSearchModule::IsEnabled())
		{
			return;
		}

		// On-disk data only: in-memory lookups aren't safe off the game thread.
		FAssetData Asset = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(Record.ObjectPath), /*bIncludeOnlyOnDiskAssets=*/true);
		if (!Asset.IsValid())
		{
			++NumMissing;
			continue;
		}
		if (Record.Codes.Num() != Header.CodeSize)
		{
			++NumMalformed;
			continue;
		}

		const int64 AssetID = GetAssetIndexID(Asset);
		AddedIDs.Add(AssetID);
		CaptionLookup->RecordRanges.Add(AssetID, RecordRanges[RecordIndex]);
		// Shipped records always target the live index. A record that differs from the cached entry for the same asset
		// replaces it, and the index keeps only visible entries resident, so hidden records are added too and appear when
		// visibility changes.
		FQuantizedAssetRecord& Added = Batch.AddDefaulted_GetRef();
		Added.PackageHash = GetPackageSavedHash(Asset.PackageName);
		Added.Asset = MoveTemp(Asset);
		Added.Codes = MoveTemp(Record.Codes);
		Added.Caption = MoveTemp(Record.Caption);
		Added.Keywords = MoveTemp(Record.Keywords);
		if (Batch.Num() == MaxBatchRecords)
		{
			Index.AddQuantizedBatch(MoveTemp(Batch), IndexId);
			Batch.Reset(MaxBatchRecords);
		}
	}
	Index.AddQuantizedBatch(MoveTemp(Batch), IndexId);
	Index.ShrinkAfterBulkAdd();

	SetShippedCaptionLookup(MoveTemp(CaptionLookup));
	UE_LOGF(LogSemanticSearch, Log, "Added %d assets from shipped index %ls (%d not in the asset registry, %d malformed)",
		AddedIDs.Num(), *Path, NumMissing, NumMalformed);

	// The cache keeps records added from earlier shipped files. Cooked assets other than referenced content can't be
	// indexed locally, so such a cooked asset in the index that this file didn't add is left over from an older file,
	// and is removed.
	TArray<int64> StaleCandidates;
	AssetRegistry.EnumerateAllAssets([&AddedIDs, &StaleCandidates](const FAssetData& Asset)
		{
			// The mount check is done here instead of by the asset registry, which would run it on every asset
			// while holding the read lock that the game thread's asset registry tick waits on.
			if (Asset.HasAnyPackageFlags(PKG_Cooked) && !FindReferencedPackageHash(Asset.PackageName)
				&& FPackageName::IsValidPath(FNameBuilder(Asset.PackageName).ToView()))
			{
				const int64 ID = GetAssetIndexID(Asset);
				if (!AddedIDs.Contains(ID))
				{
					StaleCandidates.Add(ID);
				}
			}
			return true;
		}, UE::AssetRegistry::EEnumerateAssetsFlags::OnlyOnDiskAssets | UE::AssetRegistry::EEnumerateAssetsFlags::AllowUnmountedPaths);

	Index.ContainsAsync(MoveTemp(StaleCandidates), [](TSet<int64>&& StaleIDs)
		{
			for (int64 ID : StaleIDs)
			{
				FHybridSearchIndex::Get().RemoveById(ID);
			}
			if (!StaleIDs.IsEmpty())
			{
				UE_LOGF(LogSemanticSearch, Log, "Removed %d saved entries left over from an older shipped index", StaleIDs.Num());
			}
		});
}

UE::Tasks::FTask LaunchAddShippedIndex(int32 ExpectedDimension, const UE::Tasks::FTask& Prerequisite)
{
	check(IsInGameThread());

	return UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[ExpectedDimension]()
		{
			AddShippedIndex(ExpectedDimension);
		},
		Prerequisite, UE::Tasks::ETaskPriority::BackgroundNormal);
}

bool TryGetShippedCaption(const FAssetData& Asset, FString& OutCaption, TArray<FString>& OutKeywords)
{
	TSharedPtr<const FShippedCaptionLookup, ESPMode::ThreadSafe> Lookup;
	{
		FReadScopeLock Lock(GShippedCaptionLookupLock);
		Lookup = GShippedCaptionLookup;
	}
	if (!Lookup)
	{
		return false;
	}
	const FShippedIndexRecordRange* Range = Lookup->RecordRanges.Find(GetAssetIndexID(Asset));
	if (!Range)
	{
		return false;
	}

	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(Range->Size);
	{
		TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Lookup->Path));
		if (!File || !File->Seek(Range->Offset) || !File->Read(Bytes.GetData(), Bytes.Num()))
		{
			return false;
		}
	}

	FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);
	FShippedIndexRecord Record;
	SerializeRecord(Reader, Record);
	// The file can be replaced after it was loaded, so the record must still be this asset's
	if (Reader.IsError() || Record.ObjectPath != Asset.GetObjectPathString())
	{
		return false;
	}
	OutCaption = MoveTemp(Record.Caption);
	OutKeywords = MoveTemp(Record.Keywords);
	return true;
}

}
