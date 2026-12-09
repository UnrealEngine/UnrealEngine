// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetSearchCache.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Algo/BinarySearch.h"
#include "Async/UniqueLock.h"
#include "Containers/StringView.h"
#include "HAL/FileManager.h"
#include "HAL/FileManagerGeneric.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Crc.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace UE::SemanticSearch
{

namespace AssetSearchCachePrivate
{
	constexpr uint32 FileMagic = 0x48594258; // HYBX
	constexpr uint32 RecordMagic = 0x53434152;
	constexpr uint32 Version = 3; // Compact record headers, paths, and document frequencies.
	constexpr uint32 HeaderSize = 21;
	constexpr uint32 MaxMetadataBytes = 64 * 1024;
	constexpr uint32 MaxRecordBytes = 4 * 1024 * 1024;
	constexpr int64 MaxPendingMemoryBytes = 1024 * 1024 * 1024;
	constexpr uint32 BufferSize = 64 * 1024;
	// Space lookup checkpoints by bytes rather than records to bound the bytes read per exact lookup whether records
	// hold small PQ codes or full float vectors. Checkpoints cost about 16 bytes per 16 KB of file.
	constexpr int64 LookupCheckpointBytes = 16 * 1024;
	// Records start within LookupCheckpointBytes of their checkpoint, so this reads a whole interval unless its last
	// record is oversized. That record's remainder is read only when it is selected.
	constexpr int64 LookupReadBytes = 2 * LookupCheckpointBytes;
	constexpr uint8 HasVector = 1;
	constexpr uint8 HasText = 2;
	constexpr uint8 OmittedObjectName = 4;
	constexpr uint8 PermanentFailure = 8;

	struct FRecordHeader
	{
		uint32 Magic = RecordMagic;
		uint32 Size = 0;
		int64 ID = 0;
		uint32 MetadataBytes = 0;
		uint8 Flags = 0;

		void Serialize(FArchive& Ar)
		{
			Ar << Magic << Size << ID << MetadataBytes << Flags;
		}

		uint32 GetVectorBytes(int32 VectorBytes) const
		{
			if (Flags & HasVector)
			{
				return uint32(VectorBytes);
			}
			return 0;
		}

		bool IsValid(int32 VectorBytes) const
		{
			const uint64 MinimumSize = uint64(HeaderSize) + MetadataBytes + GetVectorBytes(VectorBytes) + sizeof(uint32);
			return Magic == RecordMagic && ID >= 0 && MetadataBytes <= MaxMetadataBytes
				&& Size <= MaxRecordBytes && Size >= MinimumSize && VectorBytes > 0
				&& (Flags & ~(HasVector | HasText | OmittedObjectName | PermanentFailure)) == 0
				&& bool(Flags & HasText) == (Size > MinimumSize);
		}
	};

	bool RestoreBackup(const FString& Path)
	{
		IFileManager& FileManager = IFileManager::Get();
		const FString BackupPath = Path + TEXT(".bak");
		return FileManager.FileExists(*Path) || !FileManager.FileExists(*BackupPath)
			|| FileManager.Move(*Path, *BackupPath, false, false, false, true);
	}

	TUniquePtr<FArchive> OpenReader(const FString& Path)
	{
		// Some platforms can open a directory for reading. Treat a directory at the cache path as a missing cache,
		// so a failed save does not keep a reader on it whose size breaks record reads and later saves.
		if (!RestoreBackup(Path) || !IFileManager::Get().FileExists(*Path))
		{
			return nullptr;
		}
		TUniquePtr<IFileHandle> Handle(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path, true));
		if (!Handle)
		{
			return nullptr;
		}
		const int64 Size = Handle->Size();
		return MakeUnique<FArchiveFileReaderGeneric>(Handle.Release(), *Path, Size, BufferSize);
	}

	bool ReplaceFile(const FString& Destination, const FString& Source)
	{
		IFileManager& FileManager = IFileManager::Get();
		if (!RestoreBackup(Destination))
		{
			return false;
		}

		// Like package saving, retain the original until the completed replacement is published.
		// A fixed backup name also lets OpenReader recover a save interrupted between the moves.
		const FString BackupPath = Destination + TEXT(".bak");
		const bool bHasOriginal = FileManager.FileExists(*Destination);
		if (bHasOriginal && (!FileManager.Delete(*BackupPath, false, false, true)
			|| !FileManager.Move(*BackupPath, *Destination, false, false, false, true)))
		{
			return false;
		}
		if (!FileManager.Move(*Destination, *Source, false, false, false, true))
		{
			if (bHasOriginal)
			{
				// Keep the backup if rollback fails; a later open or save can retry recovery.
				RestoreBackup(Destination);
			}
			return false;
		}
		FileManager.Delete(*BackupPath, false, false, true);
		return true;
	}

	bool ReadHeader(
		FArchive& Ar,
		int64 Offset,
		int32 VectorBytes,
		FRecordHeader& OutHeader)
	{
		if (Offset < 0 || Offset > Ar.TotalSize() - HeaderSize)
		{
			return false;
		}
		Ar.Seek(Offset);
		OutHeader.Serialize(Ar);

		return !Ar.IsError() && OutHeader.IsValid(VectorBytes) && OutHeader.Size <= Ar.TotalSize() - Offset;
	}

	bool ReadMetadataBytes(TConstArrayView<uint8> Bytes, FAssetSearchCacheMetadata& OutMetadata)
	{
		if (Bytes.Num() < int32(sizeof(int32) + sizeof(FIoHash)))
		{
			return false;
		}
		FMemoryReaderView Ar(Bytes);
		int32 Characters = 0;
		Ar << Characters;
		int32 CharacterBytes = 1;
		if (Characters < 0)
		{
			CharacterBytes = 2;
		}
		// Bound FString's signed length before its deserializer allocates.
		if (Characters == MIN_int32 || int64(FMath::Abs(Characters)) * CharacterBytes > Ar.TotalSize() - Ar.Tell())
		{
			return false;
		}

		Ar.Seek(0);
		Ar << OutMetadata.AssetPath << OutMetadata.PackageHash;

		return !Ar.IsError() && Ar.Tell() == Ar.TotalSize();
	}

	bool DecodeHeader(TConstArrayView<uint8> Bytes, int32 VectorBytes, FRecordHeader& Header, bool bMetadataOnly)
	{
		if (Bytes.Num() < int32(HeaderSize))
		{
			return false;
		}

		FMemoryReaderView Ar(Bytes);
		Header.Serialize(Ar);
		if (!Header.IsValid(VectorBytes) || Header.MetadataBytes > uint32(Bytes.Num()) - HeaderSize)
		{
			return false;
		}

		if (!bMetadataOnly)
		{
			if (Bytes.Num() != Header.Size)
			{
				return false;
			}
			uint32 StoredCRC = 0;
			Ar.Seek(Header.Size - sizeof(uint32));
			Ar << StoredCRC;
			if (FCrc::MemCrc32(Bytes.GetData(), Bytes.Num() - sizeof(uint32)) != StoredCRC)
			{
				return false;
			}
		}

		return true;
	}

	template <typename CharacterType>
	bool IsValidOmittedPath(TConstArrayView<uint8> Bytes, int32 CharacterCount)
	{
		int32 LastSlash = INDEX_NONE;
		for (int32 Index = 0; Index < CharacterCount - 1; ++Index)
		{
			CharacterType Character;
			// UTF-16 metadata can start at an unaligned file offset.
			FMemory::Memcpy(&Character, Bytes.GetData() + Index * sizeof(CharacterType), sizeof(CharacterType));

			if (Character == '.' || Character == ':')
			{
				return false;
			}

			if (Character == '/')
			{
				LastSlash = Index;
			}
		}

		return LastSlash != INDEX_NONE && LastSlash < CharacterCount - 2;
	}

	bool ValidateMetadata(TConstArrayView<uint8> Bytes, bool bOmittedObjectName)
	{
		if (Bytes.Num() < int32(sizeof(int32) + sizeof(FIoHash)))
		{
			return false;
		}

		FMemoryReaderView Ar(Bytes);
		int32 Characters = 0;
		Ar << Characters;
		if (Characters == MIN_int32)
		{
			return false;
		}

		const int32 CharacterCount = FMath::Abs(Characters);
		int32 CharacterBytes = 1;
		if (Characters < 0)
		{
			CharacterBytes = 2;
		}
		if (int64(CharacterCount) * CharacterBytes + sizeof(int32) + sizeof(FIoHash) != Bytes.Num())
		{
			return false;
		}

		if (bOmittedObjectName)
		{
			const TConstArrayView<uint8> PathBytes = Bytes.Slice(sizeof(int32), CharacterCount * CharacterBytes);
			if (CharacterBytes == 2)
			{
				return IsValidOmittedPath<uint16>(PathBytes, CharacterCount);
			}
			return IsValidOmittedPath<uint8>(PathBytes, CharacterCount);
		}

		return true;
	}

	bool DecodePayload(TConstArrayView<uint8> Bytes, int32 VectorBytes, FAssetSearchCachePayload& OutRecord)
	{
		FRecordHeader Header;
		if (!DecodeHeader(Bytes, VectorBytes, Header, false)
			|| !ValidateMetadata(Bytes.Slice(HeaderSize, Header.MetadataBytes), (Header.Flags & OmittedObjectName) != 0))
		{
			return false;
		}

		const uint32 StoredVectorBytes = Header.GetVectorBytes(VectorBytes);
		const uint32 TextOffset = HeaderSize + Header.MetadataBytes + StoredVectorBytes;
		OutRecord.ID = Header.ID;
		OutRecord.Vector = Bytes.Slice(HeaderSize + Header.MetadataBytes, StoredVectorBytes);
		OutRecord.Text = Bytes.Slice(TextOffset, Header.Size - TextOffset - sizeof(uint32));
		return true;
	}

	bool DecodeRecord(TConstArrayView<uint8> Bytes, int32 VectorBytes, FAssetSearchCacheRecord& OutRecord, bool bMetadataOnly)
	{
		FRecordHeader Header;
		if (!DecodeHeader(Bytes, VectorBytes, Header, bMetadataOnly))
		{
			return false;
		}

		if (!ReadMetadataBytes(Bytes.Slice(HeaderSize, Header.MetadataBytes), OutRecord))
		{
			return false;
		}

		if (Header.Flags & OmittedObjectName)
		{
			FString& Path = OutRecord.AssetPath;
			int32 SlashIndex;
			if (!Path.FindLastChar(TEXT('/'), SlashIndex) || SlashIndex == Path.Len() - 1
				|| Path.Contains(TEXT(".")) || Path.Contains(TEXT(":")))
			{
				return false;
			}

			const int32 PathLength = Path.Len();
			const int32 NameLength = PathLength - SlashIndex - 1;
			TArray<TCHAR>& Characters = Path.GetCharArray();
			Characters.SetNumUninitialized(PathLength + NameLength + 2, EAllowShrinking::No);
			Characters[PathLength] = TEXT('.');
			FMemory::Memcpy(Characters.GetData() + PathLength + 1, Characters.GetData() + SlashIndex + 1, NameLength * sizeof(TCHAR));
			Characters.Last() = TEXT('\0');
		}

		OutRecord.ID = Header.ID;
		OutRecord.bHasVector = (Header.Flags & HasVector) != 0;
		OutRecord.bHasText = (Header.Flags & HasText) != 0;
		OutRecord.bPermanentFailure = (Header.Flags & PermanentFailure) != 0;
		OutRecord.Vector.Reset();
		OutRecord.Text.Reset();

		if (!bMetadataOnly)
		{
			const uint32 StoredVectorBytes = Header.GetVectorBytes(VectorBytes);
			const uint32 TextOffset = HeaderSize + Header.MetadataBytes + StoredVectorBytes;
			OutRecord.Vector = Bytes.Slice(HeaderSize + Header.MetadataBytes, StoredVectorBytes);
			OutRecord.Text = Bytes.Slice(TextOffset, Header.Size - TextOffset - sizeof(uint32));
		}

		return true;
	}
}

void FAssetSearchCache::FLookupIndex::Add(int64 ID, int64 Offset)
{
	if (Checkpoints.IsEmpty() || Offset - Checkpoints.Last().Offset >= AssetSearchCachePrivate::LookupCheckpointBytes)
	{
		Checkpoints.Add({IDs.Num(), Offset});
	}
	IDs.Add(ID);
}

FAssetSearchCache::FAssetSearchCache() = default;

FAssetSearchCache::~FAssetSearchCache()
{
	FScopeLock Scope(&Lock);
	CloseLocked();
}

void FAssetSearchCache::CloseLocked()
{
	Reader.Reset();
	if (bTemporary)
	{
		IFileManager::Get().Delete(*Path);
	}

	Updates.Empty();
	RecordsOffset = 0;
	PersistedCount = 0;
	LookupIndex = {};
	PendingPayloadBytes = 0;
	bPendingRead = false;
	++FileRevision;
	++UpdateRevision;
}

void FAssetSearchCache::Create(const FString& InPath, const FAssetSearchCachePolicy& InPolicy, bool bRetryRead)
{
	FScopeLock Scope(&Lock);
	CloseLocked();
	bTemporary = InPath.IsEmpty();
	if (bTemporary)
	{
		Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearch") / (FGuid::NewGuid().ToString() + TEXT(".bin"));
	}
	else
	{
		Path = InPath;
	}
	Policy = InPolicy;
	bPendingRead = bRetryRead && !bTemporary;
}

bool FAssetSearchCache::NeedsReadRetry() const
{
	FScopeLock Scope(&Lock);
	return bPendingRead;
}

bool FAssetSearchCache::Open(
	const FString& InPath,
	FAssetSearchCachePolicy& OutPolicy,
	TSet<int64>* OutPermanentFailures,
	TFunctionRef<bool()> ShouldCancel,
	EAssetSearchCacheOpenResult* OutResult,
	TFunctionRef<bool(const FAssetSearchCacheMetadata&)> IsFailureCurrent)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAssetSearchCache::Open);
	using namespace AssetSearchCachePrivate;
	FScopeLock Scope(&Lock);
	CloseLocked();
	bTemporary = false;
	Path = InPath;
	EAssetSearchCacheOpenResult Result = EAssetSearchCacheOpenResult::Invalid;
	TUniquePtr<FArchive> Ar;
	ON_SCOPE_EXIT
	{
		if (Ar && Ar->IsError())
		{
			Result = EAssetSearchCacheOpenResult::ReadError;
		}
		bPendingRead = Result == EAssetSearchCacheOpenResult::ReadError;
		if (bPendingRead)
		{
			Policy = {};
		}
		if (OutResult)
		{
			*OutResult = Result;
		}
	};

	if (ShouldCancel())
	{
		Result = EAssetSearchCacheOpenResult::Canceled;
		return false;
	}

	Ar = OpenReader(Path);
	if (!Ar)
	{
		Result = IFileManager::Get().FileExists(*Path) || IFileManager::Get().FileExists(*(Path + TEXT(".bak")))
			? EAssetSearchCacheOpenResult::ReadError : EAssetSearchCacheOpenResult::NotFound;
		return false;
	}
	if (Ar->TotalSize() < 0)
	{
		Result = EAssetSearchCacheOpenResult::ReadError;
		return false;
	}

	if (Ar->TotalSize() < 45)
	{
		return false;
	}
	uint32 Magic = 0;
	uint32 FileVersion = 0;
	*Ar << Magic << FileVersion;
	if (Ar->IsError() || Magic != FileMagic || FileVersion != Version)
	{
		return false;
	}

	int32 CodebookSize = 0;
	int32 RecordCount = 0;
	*Ar << Policy.IndexType << Policy.Dimension << Policy.VectorBytes << Policy.CodebookHash << CodebookSize;
	if (Ar->IsError() || Policy.IndexType > 1 || Policy.Dimension <= 0 || Policy.Dimension > 65536
		|| Policy.VectorBytes <= 0 || Policy.VectorBytes > int32(MaxRecordBytes)
		|| CodebookSize < 0 || CodebookSize > 64 * 1024 * 1024 || CodebookSize > Ar->TotalSize() - Ar->Tell() - int64(sizeof(int32)))
	{
		return false;
	}

	Policy.Codebook.SetNumUninitialized(CodebookSize);
	Ar->Serialize(Policy.Codebook.GetData(), CodebookSize);
	*Ar << RecordCount;
	if (Ar->IsError() || RecordCount < 0 || int64(RecordCount) * int64(HeaderSize + sizeof(uint32)) > Ar->TotalSize() - Ar->Tell()
		|| (RecordCount == 0 && Ar->Tell() != Ar->TotalSize()))
	{
		return false;
	}

	TSet<int64> PermanentFailures;
	TArray<uint8> FailureBuffer;
	FAssetSearchCacheRecord Failure;
	FLookupIndex OpenedIndex;
	OpenedIndex.IDs.Reserve(RecordCount);
	const int64 DataStart = Ar->Tell();
	int64 Offset = DataStart;
	int64 PreviousID = -1;
	for (int32 Index = 0; Index < RecordCount; ++Index)
	{
		if (ShouldCancel())
		{
			Result = EAssetSearchCacheOpenResult::Canceled;
			return false;
		}

		FRecordHeader Header;
		if (!ReadHeader(*Ar, Offset, Policy.VectorBytes, Header) || Header.ID <= PreviousID)
		{
			return false;
		}
		OpenedIndex.Add(Header.ID, Offset);

		if (OutPermanentFailures && (Header.Flags & PermanentFailure))
		{
			FailureBuffer.SetNumUninitialized(Header.Size, EAllowShrinking::No);
			FMemoryWriter HeaderWriter(FailureBuffer);
			Header.Serialize(HeaderWriter);
			Ar->Serialize(FailureBuffer.GetData() + HeaderSize, Header.Size - HeaderSize);
			if (Ar->IsError())
			{
				return false;
			}
			if (DecodeRecord(FailureBuffer, Policy.VectorBytes, Failure, false) && IsFailureCurrent(Failure))
			{
				PermanentFailures.Add(Header.ID);
			}
		}

		PreviousID = Header.ID;
		Offset += Header.Size;
	}

	if (Offset != Ar->TotalSize())
	{
		return false;
	}

	RecordsOffset = DataStart;
	PersistedCount = RecordCount;
	LookupIndex = MoveTemp(OpenedIndex);
	Reader = MoveTemp(Ar);
	Result = EAssetSearchCacheOpenResult::Success;
	OutPolicy = Policy;

	if (OutPermanentFailures)
	{
		*OutPermanentFailures = MoveTemp(PermanentFailures);
	}

	return true;
}

bool FAssetSearchCache::MakeRoomForUpdateLocked(int64 AdditionalBytes)
{
	// The per-file budget trades pending RAM for fewer full rewrites during bulk indexing.
	// Reserve room for each shared update allocation, including its reference controller and allocator overhead.
	const int64 PendingUpdateBytes = Updates.GetAllocatedSize() + int64(Updates.Num()) * 128;
	if (PendingPayloadBytes + PendingUpdateBytes + AdditionalBytes + 128 <= AssetSearchCachePrivate::MaxPendingMemoryBytes)
	{
		return true;
	}

	// Reaching the budget still saves synchronously on the caller.
	return SaveLocked(Path);
}

bool FAssetSearchCache::Put(const FAssetSearchCacheRecord& Record)
{
	using namespace AssetSearchCachePrivate;
	FScopeLock Scope(&Lock);
	FRecordHeader Header;
	Header.ID = Record.ID;
	if (!Record.Vector.IsEmpty())
	{
		Header.Flags |= HasVector;
	}

	if (!Record.Text.IsEmpty())
	{
		Header.Flags |= HasText;
	}

	if (Record.bPermanentFailure)
	{
		Header.Flags |= PermanentFailure;
	}

	FString AssetPath = Record.AssetPath;
	int32 DotIndex;
	int32 SlashIndex;
	if (AssetPath.FindChar(TEXT('.'), DotIndex)
		&& AssetPath.FindLastChar(TEXT('/'), SlashIndex)
		&& DotIndex > SlashIndex + 1 && !AssetPath.Contains(TEXT(":")))
	{
		const FStringView PathView(AssetPath);
		if (PathView.RightChop(DotIndex + 1).Equals(PathView.Mid(SlashIndex + 1, DotIndex - SlashIndex - 1), ESearchCase::CaseSensitive))
		{
			AssetPath.LeftInline(DotIndex);
			Header.Flags |= OmittedObjectName;
		}
	}

	TArray<uint8> Metadata;
	FMemoryWriter MetadataAr(Metadata);
	FIoHash PackageHash = Record.PackageHash;
	MetadataAr << AssetPath << PackageHash;
	Header.MetadataBytes = Metadata.Num();
	const uint64 RecordSize = uint64(HeaderSize) + Metadata.Num() + Record.Vector.Num() + Record.Text.Num() + sizeof(uint32);
	if (RecordSize > MaxRecordBytes)
	{
		return false;
	}

	Header.Size = uint32(RecordSize);
	if (!Header.IsValid(Policy.VectorBytes) || (!Record.Vector.IsEmpty() && Record.Vector.Num() != Policy.VectorBytes))
	{
		return false;
	}

	FUpdate Update;
	Update.Bytes.Reserve(Header.Size);
	FMemoryWriter Ar(Update.Bytes);
	Header.Serialize(Ar);
	Ar.Serialize(Metadata.GetData(), Metadata.Num());
	Ar.Serialize(const_cast<uint8*>(Record.Vector.GetData()), Record.Vector.Num());
	Ar.Serialize(const_cast<uint8*>(Record.Text.GetData()), Record.Text.Num());
	uint32 CRC = FCrc::MemCrc32(Update.Bytes.GetData(), Update.Bytes.Num());
	Ar << CRC;
	const FUpdateRef* Previous = Updates.Find(Record.ID);
	if (Previous && (*Previous)->Bytes == Update.Bytes)
	{
		return true;
	}

	int64 PreviousBytes = 0;
	if (Previous)
	{
		PreviousBytes = (*Previous)->Bytes.GetAllocatedSize();
	}

	if (!MakeRoomForUpdateLocked(int64(Update.Bytes.GetAllocatedSize()) - PreviousBytes))
	{
		return false;
	}

	if (const FUpdateRef* Existing = Updates.Find(Record.ID))
	{
		PendingPayloadBytes -= (*Existing)->Bytes.GetAllocatedSize();
	}

	PendingPayloadBytes += Update.Bytes.GetAllocatedSize();
	Update.Revision = ++UpdateRevision;
	Updates.Add(Record.ID, MakeShared<FUpdate, ESPMode::ThreadSafe>(MoveTemp(Update)));
	return true;
}

bool FAssetSearchCache::Remove(int64 ID)
{
	FScopeLock Scope(&Lock);
	if (ID < 0)
	{
		return false;
	}

	if (const FUpdateRef* Existing = Updates.Find(ID); Existing && (*Existing)->Bytes.IsEmpty())
	{
		return true;
	}

	if (!MakeRoomForUpdateLocked(0))
	{
		return false;
	}

	if (const FUpdateRef* Existing = Updates.Find(ID))
	{
		PendingPayloadBytes -= (*Existing)->Bytes.GetAllocatedSize();
	}

	FUpdate Update;
	Update.Revision = ++UpdateRevision;
	Updates.Add(ID, MakeShared<FUpdate, ESPMode::ThreadSafe>(MoveTemp(Update)));
	return true;
}

bool FAssetSearchCache::EnsureReaderLocked() const
{
	if (Reader && Reader->IsError())
	{
		Reader.Reset();
	}
	if (!Reader && PersistedCount > 0)
	{
		Reader = AssetSearchCachePrivate::OpenReader(Path);
		return Reader.IsValid();
	}
	return true;
}

bool FAssetSearchCache::ReadBatchLocked(
	FReadCursor& Cursor,
	TFunctionRef<bool(int64)> ShouldRead,
	bool bMetadataOnly,
	TArray<FAssetSearchCacheRecord>* OutRecords) const
{
	using namespace AssetSearchCachePrivate;
	Cursor.InvalidIDs.Reset();
	Cursor.Buffer.Reset();
	Cursor.BufferedRecords.Reset();
	if (Cursor.bComplete)
	{
		return true;
	}

	if (!EnsureReaderLocked())
	{
		return false;
	}

	if (Cursor.FileRevision != FileRevision)
	{
		Cursor.FileRevision = FileRevision;
		Cursor.Offset = RecordsOffset;
		Cursor.Remaining = PersistedCount;
		Cursor.PreviousDiskID = -1;
	}

	if (Cursor.UpdateRevision != UpdateRevision)
	{
		Cursor.UpdateRevision = UpdateRevision;
		Updates.GenerateKeyArray(Cursor.PendingIDs);
		Cursor.PendingIDs.Sort();
		Cursor.PendingIndex = Algo::UpperBound(Cursor.PendingIDs, Cursor.LastID);
	}

	const double Deadline = FPlatformTime::Seconds() + 0.008;
	TArray<uint8>& Buffer = Cursor.Buffer;
	int32 ReadCount = 0;
	int64 LoadedBytes = 0;
	for (int32 Scanned = 0; Scanned < 4096 && ReadCount < 256 && LoadedBytes < 1024 * 1024; ++Scanned)
	{
		if (Scanned && FPlatformTime::Seconds() >= Deadline)
		{
			break;
		}

		FRecordHeader Header;
		const bool bHasDiskRecord = Cursor.Remaining > 0;
		if (bHasDiskRecord && (!Reader || !ReadHeader(*Reader, Cursor.Offset, Policy.VectorBytes, Header) || Header.ID <= Cursor.PreviousDiskID))
		{
			Cursor.bComplete = true;
			return false;
		}

		if (bHasDiskRecord && Header.ID <= Cursor.LastID)
		{
			Cursor.Offset += Header.Size;
			Cursor.PreviousDiskID = Header.ID;
			--Cursor.Remaining;
			continue;
		}

		const bool bHasUpdate = Cursor.PendingIndex < Cursor.PendingIDs.Num();
		if (!bHasDiskRecord && !bHasUpdate)
		{
			Cursor.bComplete = true;
			Cursor.PendingIDs.Empty();
			return !Reader || Cursor.Offset == Reader->TotalSize();
		}

		const bool bUseUpdate = bHasUpdate && (!bHasDiskRecord || Cursor.PendingIDs[Cursor.PendingIndex] <= Header.ID);
		int64 ID = Header.ID;
		if (bUseUpdate)
		{
			ID = Cursor.PendingIDs[Cursor.PendingIndex++];
		}

		if (bHasDiskRecord && Header.ID == ID)
		{
			Cursor.Offset += Header.Size;
			Cursor.PreviousDiskID = Header.ID;
			--Cursor.Remaining;
		}

		Cursor.LastID = ID;
		if (!ShouldRead(ID))
		{
			continue;
		}

		if (OutRecords)
		{
			// Owning consumers can decode immediately; only payload views need the whole batch retained.
			Buffer.Reset();
		}

		const int32 BufferOffset = Buffer.Num();
		if (bUseUpdate)
		{
			const TArray<uint8>& Bytes = Updates.FindChecked(ID)->Bytes;
			if (Bytes.IsEmpty())
			{
				continue;
			}
			Buffer.Append(Bytes);
		}
		else
		{
			uint32 ReadSize = Header.Size;
			if (bMetadataOnly)
			{
				ReadSize = HeaderSize + Header.MetadataBytes;
			}

			Buffer.AddUninitialized(ReadSize);
			// Rewinding before the archive's read-ahead window would turn every record into a disk read.
			FMemoryWriter HeaderWriter(Buffer);
			HeaderWriter.Seek(BufferOffset);
			Header.Serialize(HeaderWriter);
			Reader->Serialize(Buffer.GetData() + BufferOffset + HeaderSize, ReadSize - HeaderSize);
			if (Reader->IsError())
			{
				Cursor.bComplete = true;
				return false;
			}
		}

		if (OutRecords)
		{
			FAssetSearchCacheRecord Record;
			if (DecodeRecord(Buffer, Policy.VectorBytes, Record, bMetadataOnly))
			{
				LoadedBytes += Record.Vector.Num() + Record.Text.Num() + Record.AssetPath.GetAllocatedSize();
				OutRecords->Add(MoveTemp(Record));
				++ReadCount;
			}
			else
			{
				Cursor.InvalidIDs.Add(ID);
			}
		}
		else
		{
			Cursor.BufferedRecords.Add({ID, BufferOffset, Buffer.Num() - BufferOffset});
			LoadedBytes += Buffer.Num() - BufferOffset;
			++ReadCount;
		}
	}

	return true;
}

bool FAssetSearchCache::ReadBatch(FReadCursor& Cursor,
	TFunctionRef<bool(int64)> ShouldRead,
	TArray<FAssetSearchCacheRecord>& OutRecords,
	bool bMetadataOnly) const
{
	FScopeLock Scope(&Lock);
	OutRecords.Reset();
	return ReadBatchLocked(Cursor, ShouldRead, bMetadataOnly, &OutRecords);
}

bool FAssetSearchCache::ReadPayloadBatch(FReadCursor& Cursor, TFunctionRef<bool(int64)> ShouldRead,
	TArray<FAssetSearchCachePayload>& OutRecords, TFunction<bool(FStringView)> IsPathOwned) const
{
	FScopeLock Scope(&Lock);
	OutRecords.Reset();
	const bool bRead = ReadBatchLocked(Cursor, ShouldRead, false, nullptr);
	OutRecords.Reserve(Cursor.BufferedRecords.Num());
	// Form views only after the last buffer growth. Saves and updates cannot invalidate this cursor-owned storage.
	for (const FReadCursor::FBufferedRecord& Buffered : Cursor.BufferedRecords)
	{
		const TConstArrayView<uint8> Bytes = MakeArrayView(Cursor.Buffer).Slice(Buffered.Offset, Buffered.Size);
		FAssetSearchCachePayload Record;
		if (AssetSearchCachePrivate::DecodePayload(Bytes, Policy.VectorBytes, Record))
		{
			if (IsPathOwned)
			{
				FAssetSearchCacheRecord Metadata;
				if (!AssetSearchCachePrivate::DecodeRecord(Bytes, Policy.VectorBytes, Metadata, true))
				{
					Cursor.InvalidIDs.Add(Buffered.ID);
					continue;
				}
				if (!IsPathOwned(Metadata.AssetPath))
				{
					continue;
				}
			}
			OutRecords.Add(Record);
		}
		else
		{
			Cursor.InvalidIDs.Add(Buffered.ID);
		}
	}

	return bRead;
}

bool FAssetSearchCache::ReadSelected(TConstArrayView<int64> SortedIDs, TArray<FAssetSearchCacheRecord>& OutRecords,
	TArray<int64>& OutInvalidIDs, bool bMetadataOnly) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAssetSearchCache::ReadSelected);
	using namespace AssetSearchCachePrivate;
	FScopeLock Scope(&Lock);
	OutRecords.Reset();
	OutInvalidIDs.Reset();
	// Records of a file that could not be read are unknown, never absent.
	bool bReadable = !bPendingRead && EnsureReaderLocked();
	bool bComplete = bReadable;
	const int64 FileSize = Reader ? Reader->TotalSize() : 0;

	TArray<uint8> Buffer;
	// One read per interval replaces a small read per header and the archive's read-ahead around each hit.
	TArray<uint8> Interval;
	int32 IntervalCheckpoint = INDEX_NONE;
	int64 IntervalOffset = 0;
	// The sequential position lets ascending hits within one interval share a single walk.
	int32 Ordinal = PersistedCount;
	int64 Offset = 0;
	for (int64 ID : SortedIDs)
	{
		if (const FUpdateRef* Update = Updates.Find(ID))
		{
			const TArray<uint8>& Bytes = (*Update)->Bytes;
			if (!Bytes.IsEmpty())
			{
				FAssetSearchCacheRecord Record;
				if (DecodeRecord(Bytes, Policy.VectorBytes, Record, bMetadataOnly))
				{
					OutRecords.Add(MoveTemp(Record));
				}
				else
				{
					OutInvalidIDs.Add(ID);
				}
			}
			continue;
		}

		if (!bReadable)
		{
			continue;
		}

		const int32 Target = Algo::BinarySearch(LookupIndex.IDs, ID);
		if (Target == INDEX_NONE)
		{
			continue;
		}

		const int32 CheckpointIndex = Algo::UpperBoundBy(LookupIndex.Checkpoints, Target, &FLookupIndex::FCheckpoint::Ordinal) - 1;
		const FLookupIndex::FCheckpoint& Checkpoint = LookupIndex.Checkpoints[CheckpointIndex];
		if (Ordinal > Target || Checkpoint.Ordinal > Ordinal)
		{
			Ordinal = Checkpoint.Ordinal;
			Offset = Checkpoint.Offset;
		}

		if (CheckpointIndex != IntervalCheckpoint)
		{
			int64 IntervalEnd = FileSize;
			if (CheckpointIndex + 1 < LookupIndex.Checkpoints.Num())
			{
				IntervalEnd = LookupIndex.Checkpoints[CheckpointIndex + 1].Offset;
			}
			IntervalCheckpoint = INDEX_NONE;
			if (Reader && Checkpoint.Offset >= 0 && Checkpoint.Offset < IntervalEnd && IntervalEnd <= FileSize)
			{
				Interval.SetNumUninitialized(int32(FMath::Min(IntervalEnd - Checkpoint.Offset, LookupReadBytes)), EAllowShrinking::No);
				Reader->Seek(Checkpoint.Offset);
				Reader->Serialize(Interval.GetData(), Interval.Num());
				if (!Reader->IsError())
				{
					IntervalCheckpoint = CheckpointIndex;
					IntervalOffset = Checkpoint.Offset;
				}
			}
		}

		FMemoryReaderView IntervalReader(MakeArrayView(Interval));
		FRecordHeader Header;
		bool bFound = false;
		while (IntervalCheckpoint == CheckpointIndex && Offset <= FileSize - HeaderSize)
		{
			const int64 IntervalPosition = Offset - IntervalOffset;
			if (IntervalPosition >= 0 && IntervalPosition <= Interval.Num() - int64(HeaderSize))
			{
				IntervalReader.Seek(IntervalPosition);
				Header.Serialize(IntervalReader);
			}
			else
			{
				// One request keeps a header outside the buffered bytes from filling the archive's read-ahead.
				uint8 HeaderBytes[HeaderSize] = {};
				Reader->Seek(Offset);
				Reader->Serialize(HeaderBytes, HeaderSize);
				FMemoryReaderView HeaderReader(MakeArrayView(HeaderBytes));
				Header.Serialize(HeaderReader);
			}

			if (Reader->IsError() || !Header.IsValid(Policy.VectorBytes) || Header.Size > FileSize - Offset
				|| Header.ID != LookupIndex.IDs[Ordinal])
			{
				break;
			}
			if (Ordinal == Target)
			{
				bFound = true;
				break;
			}
			Offset += Header.Size;
			++Ordinal;
		}

		if (!bFound)
		{
			bReadable = false;
			bComplete = false;
			continue;
		}

		uint32 ReadSize = Header.Size;
		if (bMetadataOnly)
		{
			ReadSize = HeaderSize + Header.MetadataBytes;
		}
		Buffer.SetNumUninitialized(ReadSize, EAllowShrinking::No);
		const int64 IntervalPosition = Offset - IntervalOffset;
		int64 BufferedBytes = 0;
		if (IntervalPosition >= 0 && IntervalPosition < Interval.Num())
		{
			BufferedBytes = FMath::Min<int64>(ReadSize, Interval.Num() - IntervalPosition);
			FMemory::Memcpy(Buffer.GetData(), Interval.GetData() + IntervalPosition, BufferedBytes);
		}
		if (BufferedBytes < ReadSize)
		{
			Reader->Seek(Offset + BufferedBytes);
			Reader->Serialize(Buffer.GetData() + BufferedBytes, ReadSize - BufferedBytes);
			if (Reader->IsError())
			{
				bReadable = false;
				bComplete = false;
				continue;
			}
		}

		Offset += Header.Size;
		++Ordinal;
		FAssetSearchCacheRecord Record;
		if (DecodeRecord(Buffer, Policy.VectorBytes, Record, bMetadataOnly))
		{
			OutRecords.Add(MoveTemp(Record));
		}
		else
		{
			OutInvalidIDs.Add(ID);
		}
	}

	return bComplete;
}

int32 FAssetSearchCache::GetSelectedCapacity(int32 SelectedCount) const
{
	FScopeLock Scope(&Lock);
	return int32(FMath::Min<int64>(SelectedCount, int64(PersistedCount) + Updates.Num()));
}

bool FAssetSearchCache::Enumerate(TFunctionRef<bool(const FAssetSearchCacheMetadata&)> Visit) const
{
	FReadCursor Cursor;
	TArray<FAssetSearchCacheRecord> Records;
	while (!Cursor.bComplete)
	{
		if (!ReadBatch(Cursor, [](int64) { return true; }, Records, true))
		{
			return false;
		}

		for (const FAssetSearchCacheRecord& Record : Records)
		{
			if (!Visit(Record))
			{
				return false;
			}
		}
	}

	return true;
}

bool FAssetSearchCache::SaveLocked(const FString& Destination, TFunctionRef<bool()> ShouldCancel, TDynamicUniqueLock<FCriticalSection>* LockScope)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAssetSearchCache::SaveLocked);
	using namespace AssetSearchCachePrivate;
	if (bPendingRead)
	{
		if (Policy.Dimension <= 0 || Policy.VectorBytes <= 0)
		{
			return false;
		}

		// Merge the original records only after a complete read. A transient failure must never become an empty cache.
		FAssetSearchCache Recovered;
		FAssetSearchCachePolicy SavedPolicy;
		EAssetSearchCacheOpenResult Result;
		if (Recovered.Open(Path, SavedPolicy, nullptr, ShouldCancel, &Result))
		{
			if (Recovered.IsCompatible(Policy))
			{
				Reader = MoveTemp(Recovered.Reader);
				RecordsOffset = Recovered.RecordsOffset;
				PersistedCount = Recovered.PersistedCount;
				LookupIndex = MoveTemp(Recovered.LookupIndex);
			}
		}
		else if (Result == EAssetSearchCacheOpenResult::ReadError || Result == EAssetSearchCacheOpenResult::Canceled)
		{
			return false;
		}
		bPendingRead = false;
		++FileRevision;
	}

	if (!EnsureReaderLocked())
	{
		return false;
	}

	const bool bSamePath = FPaths::IsSamePath(Destination, Path);
	if (bSamePath && Updates.IsEmpty() && Reader)
	{
		return true;
	}

	if (ShouldCancel())
	{
		return false;
	}

	FAssetSearchCachePolicy SavedPolicy = Policy;
	// Snapshot references keep immutable payloads alive without copying them under the cache lock.
	TMap<int64, FUpdateRef> SavedUpdates = Updates;
	const uint64 SavedFileRevision = FileRevision;
	const int64 SavedOffset = RecordsOffset;
	const int32 SavedPersistedCount = PersistedCount;
	TUniquePtr<FArchive> SaveReader;
	if (Reader)
	{
		SaveReader = OpenReader(Path);
		if (!SaveReader)
		{
			return false;
		}
	}

	// The memory-budget spill already runs under its caller's lock. Normal saves let reads and updates proceed.
	if (LockScope)
	{
		LockScope->Unlock();
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Destination), true);
	const FString TemporaryPath = Destination + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*TemporaryPath);
	};

	TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*TemporaryPath));
	if (!Writer)
	{
		return false;
	}

	uint32 Magic = FileMagic;
	uint32 FileVersion = Version;
	int32 CodebookSize = SavedPolicy.Codebook.Num();
	int32 RecordCount = 0;
	*Writer << Magic << FileVersion << SavedPolicy.IndexType << SavedPolicy.Dimension << SavedPolicy.VectorBytes << SavedPolicy.CodebookHash << CodebookSize;
	Writer->Serialize(SavedPolicy.Codebook.GetData(), CodebookSize);
	const int64 CountOffset = Writer->Tell();
	*Writer << RecordCount;
	const int64 SavedRecordsOffset = Writer->Tell();
	TArray<int64> PendingIDs;
	SavedUpdates.GenerateKeyArray(PendingIDs);
	PendingIDs.Sort();
	int32 PendingIndex = 0;
	int32 Remaining = SavedPersistedCount;
	int64 Offset = SavedOffset;
	int64 PreviousID = -1;
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(BufferSize);
	// Only a same-path save replaces the file that later lookups read.
	FLookupIndex SavedIndex;
	if (bSamePath)
	{
		SavedIndex.IDs.Reserve(SavedPersistedCount + PendingIDs.Num());
	}

	while (Remaining || PendingIndex < PendingIDs.Num())
	{
		if (ShouldCancel())
		{
			return false;
		}

		FRecordHeader Header;
		if (Remaining && (!SaveReader || !ReadHeader(*SaveReader, Offset, SavedPolicy.VectorBytes, Header) || Header.ID <= PreviousID))
		{
			return false;
		}

		const bool bUseUpdate = PendingIndex < PendingIDs.Num() && (!Remaining || PendingIDs[PendingIndex] <= Header.ID);
		if (bUseUpdate)
		{
			const int64 ID = PendingIDs[PendingIndex++];
			const FUpdate& Update = *SavedUpdates.FindChecked(ID);
			if (!Update.Bytes.IsEmpty())
			{
				if (bSamePath)
				{
					SavedIndex.Add(ID, Writer->Tell());
				}
				Writer->Serialize(const_cast<uint8*>(Update.Bytes.GetData()), Update.Bytes.Num());
				++RecordCount;
			}
			if (!Remaining || ID != Header.ID)
			{
				continue;
			}
		}
		else
		{
			if (bSamePath)
			{
				SavedIndex.Add(Header.ID, Writer->Tell());
			}
			Header.Serialize(*Writer);
			uint32 BytesRemaining = Header.Size - HeaderSize;
			while (BytesRemaining)
			{
				const uint32 Bytes = FMath::Min<uint32>(BytesRemaining, Buffer.Num());
				SaveReader->Serialize(Buffer.GetData(), Bytes);
				Writer->Serialize(Buffer.GetData(), Bytes);
				BytesRemaining -= Bytes;
			}
			++RecordCount;
		}

		Offset += Header.Size;
		PreviousID = Header.ID;
		--Remaining;

		if (Writer->IsError() || (SaveReader && SaveReader->IsError()))
		{
			return false;
		}
	}

	if (SaveReader && Offset != SaveReader->TotalSize())
	{
		return false;
	}

	Writer->Seek(CountOffset);
	*Writer << RecordCount;
	if (!Writer->Close() || Writer->IsError())
	{
		return false;
	}
	Writer.Reset();

	if (ShouldCancel())
	{
		return false;
	}

	SaveReader.Reset();
	if (LockScope)
	{
		LockScope->Lock();
	}
	// A reset or another save may have replaced the source while this snapshot was being written.
	if (FileRevision != SavedFileRevision)
	{
		return false;
	}

	if (bSamePath)
	{
		Reader.Reset();
	}
	const bool bSaved = ReplaceFile(Destination, TemporaryPath);
	if (bSamePath)
	{
		Reader = OpenReader(Path);
	}

	if (bSamePath && bSaved)
	{
		RecordsOffset = SavedRecordsOffset;
		PersistedCount = RecordCount;
		// The reserve counted pending deletions and replacements that were not written.
		SavedIndex.IDs.Shrink();
		SavedIndex.Checkpoints.Shrink();
		LookupIndex = MoveTemp(SavedIndex);
		++FileRevision;
		// Retain the delta if reopening fails, so a failed save is never reported as clean.
		if (Reader)
		{
			for (const TPair<int64, FUpdateRef>& Saved : SavedUpdates)
			{
				const FUpdateRef* Current = Updates.Find(Saved.Key);
				if (Current && (*Current)->Revision == Saved.Value->Revision)
				{
					PendingPayloadBytes -= (*Current)->Bytes.GetAllocatedSize();
					Updates.Remove(Saved.Key);
				}
			}
			if (Updates.IsEmpty())
			{
				Updates.Empty();
			}
			++UpdateRevision;
		}
	}

	return bSaved && (!bSamePath || Reader.IsValid());
}

bool FAssetSearchCache::Save(const FString& Destination, TFunctionRef<bool()> ShouldCancel)
{
	TDynamicUniqueLock Scope(Lock);
	return SaveLocked(Destination, ShouldCancel, &Scope);
}

bool FAssetSearchCache::IsCompatible(const FAssetSearchCachePolicy& ExpectedPolicy) const
{
	FScopeLock Scope(&Lock);
	return Policy.IndexType == ExpectedPolicy.IndexType && Policy.Dimension == ExpectedPolicy.Dimension
		&& Policy.VectorBytes == ExpectedPolicy.VectorBytes && Policy.CodebookHash == ExpectedPolicy.CodebookHash;
}

bool FAssetSearchCache::IsDirty() const
{
	FScopeLock Scope(&Lock);
	return !Reader || !Updates.IsEmpty();
}

bool FAssetSearchCache::HasPendingUpdates() const
{
	FScopeLock Scope(&Lock);
	return !Updates.IsEmpty();
}

}
