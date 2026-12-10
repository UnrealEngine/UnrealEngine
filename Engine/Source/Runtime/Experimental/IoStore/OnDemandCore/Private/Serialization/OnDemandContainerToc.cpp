// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/Serialization/OnDemandContainerToc.h"

#include "Algo/BinarySearch.h"
#include "Algo/Find.h"
#include "Algo/NoneOf.h"
#include "Async/MappedFileHandle.h"
#include "Containers/ArrayView.h"
#include "Containers/ChunkedArray.h"
#include "Containers/Utf8String.h"
#include "Math/UnrealMathUtility.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/Platform.h"
#include "HAL/PlatformFileManager.h"
#include "IO/IoChunkId.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoDispatcher.h"
#include "IO/IoStatus.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/IoStoreOnDemandInternals.h"
#include "Memory/MemoryView.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Serialization/Archive.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

namespace UE::IoStore::Serialization
{

////////////////////////////////////////////////////////////////////////////////
template <typename T>
FArchive& SerializeArrayData(FArchive& Ar, const TArray<T>& Array)
{
	Ar.Serialize((void*)Array.GetData(), Array.GetTypeSize() * Array.Num());
	return Ar;
}

////////////////////////////////////////////////////////////////////////////////
/** An attached chunk as it is written, the memory must stay valid until it is serialized. */
struct FAttachedChunkToWrite
{
	FIoChunkId	ChunkId;
	FMemoryView	EncodedChunk;
};

static constexpr uint64 AttachedChunkAlignment = V2::FOnDemandAttachedChunkEntry::AttachedChunkAlignment;

static void WriteAlignmentPadding(FArchive& Ar, uint64 Alignment)
{
	static const uint8 Zeros[AttachedChunkAlignment] = {};
	check(Alignment <= AttachedChunkAlignment);

	const uint64 Pos = uint64(Ar.Tell());
	const uint64 Padding = Align(Pos, Alignment) - Pos;
	if (Padding > 0)
	{
		Ar.Serialize((void*)Zeros, int64(Padding));
	}
}

/**
 * Writes the attached chunks of one container to AttachedChunksAr. The section and each chunk are aligned relative to
 * the start of AttachedChunksAr, which is written at an aligned offset in the file. OutEntry.AttachedChunksOffset is
 * relative to the start of AttachedChunksAr until FixupAttachedChunkOffsets is called.
 */
static void SerializeAttachedChunks(
	FArchive& AttachedChunksAr,
	TArray<FAttachedChunkToWrite>&& AttachedChunks,
	V2::FOnDemandContainerEntry& OutEntry)
{
	OutEntry.AttachedChunkCount		= 0;
	OutEntry.AttachedChunksOffset	= 0;
	OutEntry.AttachedChunksSize		= 0;

	if (AttachedChunks.IsEmpty())
	{
		return;
	}

	// Sorted to allow binary search of the entries in place
	AttachedChunks.Sort([](const FAttachedChunkToWrite& Lhs, const FAttachedChunkToWrite& Rhs)
	{
		return Lhs.ChunkId < Rhs.ChunkId;
	});

	TArray<V2::FOnDemandAttachedChunkEntry> Entries;
	Entries.Reserve(AttachedChunks.Num());
	uint64 ChunkOffset = Align(uint64(AttachedChunks.Num()) * sizeof(V2::FOnDemandAttachedChunkEntry), AttachedChunkAlignment);
	for (const FAttachedChunkToWrite& AttachedChunk : AttachedChunks)
	{
		V2::FOnDemandAttachedChunkEntry& Entry = Entries.AddDefaulted_GetRef();
		Entry.ChunkId	= AttachedChunk.ChunkId;
		Entry.Offset	= IntCastChecked<uint32>(ChunkOffset);
		Entry.Size		= IntCastChecked<uint32>(AttachedChunk.EncodedChunk.GetSize());
		ChunkOffset		= Align(ChunkOffset + AttachedChunk.EncodedChunk.GetSize(), AttachedChunkAlignment);
	}

	WriteAlignmentPadding(AttachedChunksAr, AttachedChunkAlignment);
	const int64 Start = AttachedChunksAr.Tell();
	SerializeArrayData(AttachedChunksAr, Entries);
	for (int32 Index = 0; Index < AttachedChunks.Num(); ++Index)
	{
		WriteAlignmentPadding(AttachedChunksAr, AttachedChunkAlignment);
		check(AttachedChunksAr.Tell() - Start == int64(Entries[Index].Offset));

		const FMemoryView EncodedChunk = AttachedChunks[Index].EncodedChunk;
		AttachedChunksAr.Serialize((void*)EncodedChunk.GetData(), int64(EncodedChunk.GetSize()));
	}

	OutEntry.AttachedChunkCount		= uint32(Entries.Num());
	OutEntry.AttachedChunksOffset	= IntCastChecked<uint32>(Start);
	OutEntry.AttachedChunksSize		= IntCastChecked<uint32>(AttachedChunksAr.Tell() - Start);
}

/**
 * The attached chunks are written after the data of all containers and the returned padding, which aligns them in the
 * file. Makes the offsets relative to the container data base.
 */
static TIoStatusOr<uint64> FixupAttachedChunkOffsets(
	TArrayView<V2::FOnDemandContainerEntry> ContainerEntries,
	uint64 ContainerDataFileOffset,
	uint64 ContainerDataSize)
{
	if (Algo::NoneOf(ContainerEntries, [](const V2::FOnDemandContainerEntry& Entry) { return Entry.AttachedChunkCount > 0; }))
	{
		return uint64(0);
	}

	const uint64 ContainerDataEnd	= ContainerDataFileOffset + ContainerDataSize;
	const uint64 Padding			= Align(ContainerDataEnd, AttachedChunkAlignment) - ContainerDataEnd;
	for (V2::FOnDemandContainerEntry& Entry : ContainerEntries)
	{
		if (Entry.AttachedChunkCount > 0)
		{
			const uint64 AttachedChunksOffset = ContainerDataSize + Padding + Entry.AttachedChunksOffset;
			if (AttachedChunksOffset + Entry.AttachedChunksSize > MAX_uint32)
			{
				return FIoStatus(EIoErrorCode::WriteError, TEXT("Attached chunks exceed the maximum TOC size"));
			}
			Entry.AttachedChunksOffset = uint32(AttachedChunksOffset);
		}
	}

	return Padding;
}

static void WritePadding(FArchive& Ar, uint64 Padding)
{
	static const uint8 Zeros[AttachedChunkAlignment] = {};
	check(Padding < AttachedChunkAlignment);
	if (Padding > 0)
	{
		Ar.Serialize((void*)Zeros, int64(Padding));
	}
}

////////////////////////////////////////////////////////////////////////////////
FOnDemandTocStorage::FOnDemandTocStorage()
{
}

FOnDemandTocStorage::FOnDemandTocStorage(
	FIoBuffer InHeaderData,
	FIoBuffer InContainerData)
		: HeaderData(InHeaderData)
{
	ContainerData.Emplace<FMemoryStorage>(FMemoryStorage{ .Buffer = InContainerData });
}

FOnDemandTocStorage::FOnDemandTocStorage(
	FIoBuffer InHeaderData,
	TUniquePtr<IMappedFileHandle>&& File,
	TUniquePtr<IMappedFileRegion>&& Region)
		: HeaderData(InHeaderData)
{
	ContainerData.Emplace<FMappedFileStorage>(FMappedFileStorage
	{
		.MappedFile		= MoveTemp(File),
		.MappedRegion	= MoveTemp(Region)
	});
}

FOnDemandTocStorage::FOnDemandTocStorage(FOnDemandTocStorage&& Other)
	: HeaderData(MoveTemp(Other.HeaderData))
	, ContainerData(MoveTemp(Other.ContainerData))
	, AttachedChunksBuffer(MoveTemp(Other.AttachedChunksBuffer))
{
}

FOnDemandTocStorage::~FOnDemandTocStorage()
{
}

FOnDemandTocStorage& FOnDemandTocStorage::operator=(FOnDemandTocStorage&& Other)
{
	HeaderData = MoveTemp(Other.HeaderData);
	ContainerData = MoveTemp(Other.ContainerData);
	AttachedChunksBuffer = MoveTemp(Other.AttachedChunksBuffer);
	return *this;
}

FMemoryView FOnDemandTocStorage::GetView() const
{
	if (const FMemoryStorage* MemoryStorage = ContainerData.TryGet<FMemoryStorage>())
	{
		return MemoryStorage->Buffer.GetView();
	}
	else if (const FMappedFileStorage* FileStorage = ContainerData.TryGet<FMappedFileStorage>())
	{
		return MakeMemoryView(FileStorage->MappedRegion->GetMappedPtr(), FileStorage->MappedRegion->GetMappedSize());
	}

	return FMemoryView();
}

FOnDemandTocStorageType FOnDemandTocStorage::StorageType() const
{
	if (ContainerData.IsType<FMappedFileStorage>())
	{
		return FOnDemandTocStorageType::MemoryMapped;
	}
	else if (ContainerData.IsType<FMemoryStorage>())
	{
		return FOnDemandTocStorageType::Memory;
	}

	return FOnDemandTocStorageType::Invalid;
}

FMemoryView FOnDemandTocStorage::GetAttachedChunksView() const
{
	if (const FMappedFileStorage* FileStorage = ContainerData.TryGet<FMappedFileStorage>();
		FileStorage != nullptr && FileStorage->AttachedChunksRegion.IsValid())
	{
		return MakeMemoryView(FileStorage->AttachedChunksRegion->GetMappedPtr(), FileStorage->AttachedChunksRegion->GetMappedSize());
	}

	return AttachedChunksBuffer.GetView();
}

bool FOnDemandTocStorage::MapAttachedChunks(int64 Offset, int64 Size)
{
	ResetAttachedChunks();

	FMappedFileStorage* FileStorage = ContainerData.TryGet<FMappedFileStorage>();
	if (FileStorage == nullptr || FileStorage->MappedFile.IsValid() == false)
	{
		return false;
	}

	FileStorage->AttachedChunksRegion.Reset(FileStorage->MappedFile->MapRegion(Offset, Size));
	return FileStorage->AttachedChunksRegion.IsValid();
}

void FOnDemandTocStorage::SetAttachedChunks(FIoBuffer Buffer)
{
	ResetAttachedChunks();
	AttachedChunksBuffer = MoveTemp(Buffer);
}

void FOnDemandTocStorage::ResetAttachedChunks()
{
	if (FMappedFileStorage* FileStorage = ContainerData.TryGet<FMappedFileStorage>())
	{
		FileStorage->AttachedChunksRegion.Reset();
	}
	AttachedChunksBuffer = FIoBuffer();
}

////////////////////////////////////////////////////////////////////////////////
namespace V2
{

uint32 GetPackageLookupBucketBits(uint32 NumPackages)
{
	return uint32(FMath::Clamp(int32(FMath::FloorLog2(FMath::Max(NumPackages / 4u, 2u))), 1, 24));
}

uint32 GetPackageLookupSize(uint32 NumPackages, uint32 BucketBits)
{
	const uint64 Size = sizeof(uint32) * ((uint64(1) << BucketBits) + 1 + uint64(NumPackages));
	return Size <= MAX_uint32 ? uint32(Size) : 0;
}

} // namespace V2

////////////////////////////////////////////////////////////////////////////////
/** Fails with OutReason unless the runtime can read the header in place */
static bool BuildPackageLookupTables(
	const FIoBuffer& Header,
	const FIoContainerId& ContainerId,
	uint32 FileContainerFlags,
	uint32 CompressionBlockSize,
	TConstArrayView<FIoChunkId> SortedChunkIds,
	TConstArrayView<V2::FOnDemandChunkEntry> SortedChunkEntries,
	TConstArrayView<uint32> BlockSizes,
	TArray<uint32>& OutTables,
	uint32& OutNumPackages,
	uint32& OutBucketBits,
	FString& OutReason,
	bool& bOutError)
{
	if (EnumHasAnyFlags(static_cast<EIoContainerFlags>(FileContainerFlags), EIoContainerFlags::Encrypted))
	{
		OutReason = TEXT("encrypted");
		return false;
	}

	const int32 HeaderIndex = Algo::BinarySearch(SortedChunkIds, CreateContainerHeaderChunkId(ContainerId));
	if (HeaderIndex == INDEX_NONE)
	{
		OutReason = TEXT("no container header chunk");
		return false;
	}

	const V2::FOnDemandChunkEntry& HeaderEntry = SortedChunkEntries[HeaderIndex];
	const uint64 RawSize = HeaderEntry.RawSize;
	const uint64 BlockSize = CompressionBlockSize;
	if (BlockSize == 0
		|| IsAligned(BlockSize, FAES::AESBlockSize) == false
		|| RawSize == 0
		|| Header.GetSize() < RawSize
		|| Header.GetSize() != HeaderEntry.EncodedSize)
	{
		OutReason = TEXT("unexpected header size");
		return false;
	}
	const uint32 NumBlocks = uint32((RawSize + BlockSize - 1) / BlockSize);
	if (HeaderEntry.BlockInfo.Count() != NumBlocks)
	{
		OutReason = TEXT("unexpected header block count");
		return false;
	}
	for (uint32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
	{
		const uint64 RawBlockSize = FMath::Min(BlockSize, RawSize - uint64(BlockIndex) * BlockSize);
		const uint64 BlockInfoIndex = uint64(HeaderEntry.BlockInfo.Offset()) + BlockIndex;
		const uint64 EncodedBlockSize = NumBlocks == 1
			? HeaderEntry.BlockInfo.Size()
			: (BlockInfoIndex < uint64(BlockSizes.Num()) ? BlockSizes[int32(BlockInfoIndex)] : 0);
		if (EncodedBlockSize != RawBlockSize)
		{
			OutReason = TEXT("compressed header");
			return false;
		}
	}

	// FIoContainerHeaderView::Read needs 8 byte alignment
	FIoBuffer RawHeader = IsAligned(Header.GetData(), alignof(uint64))
		? FIoBuffer(FIoBuffer::Wrap, Header.GetView().Left(RawSize))
		: FIoBuffer(FIoBuffer::Clone, Header.GetView().Left(RawSize));
	FIoContainerHeaderView ContainerHeader;
	FIoContainerHeaderStorage ContainerHeaderStorage;
	if (const FIoStatus Status = FIoContainerHeaderView::Read(MoveTemp(RawHeader), EIoContainerHeaderReadOptions::None, ContainerHeader, ContainerHeaderStorage); Status.IsOk() == false)
	{
		OutReason = Status.ToString();
		return false;
	}

	const TConstArrayView<FPackageId> PackageIds = ContainerHeader.PackageIds;
	if (PackageIds.IsEmpty())
	{
		OutReason = TEXT("no packages");
		return false;
	}

	const uint32 NumPackages = uint32(PackageIds.Num());
	const uint32 BucketBits = V2::GetPackageLookupBucketBits(NumPackages);
	const uint32 Size = V2::GetPackageLookupSize(NumPackages, BucketBits);
	if (Size == 0)
	{
		OutReason = TEXT("too many packages");
		return false;
	}

	const uint32 NumBuckets = 1u << BucketBits;
	const int32 BucketShift = 64 - int32(BucketBits);
	OutTables.SetNumUninitialized(int32(Size / sizeof(uint32)));
	uint32* BucketStart = OutTables.GetData();
	uint32* PackageChunkIndex = BucketStart + NumBuckets + 1;

	// Read checked that PackageIds are strictly increasing
	uint32 PackageIndex = 0;
	for (uint32 Bucket = 0; Bucket < NumBuckets; ++Bucket)
	{
		BucketStart[Bucket] = PackageIndex;
		while (PackageIndex < NumPackages && (PackageIds[int32(PackageIndex)].Value() >> BucketShift) == Bucket)
		{
			++PackageIndex;
		}
	}
	BucketStart[NumBuckets] = PackageIndex;

	for (uint32 Index = 0; Index < NumPackages; ++Index)
	{
		const int32 ChunkIndex = Algo::BinarySearch(SortedChunkIds, CreatePackageDataChunkId(PackageIds[int32(Index)]));
		if (ChunkIndex == INDEX_NONE)
		{
			OutReason = FString::Printf(TEXT("package 0x%llX has no package chunk"), PackageIds[int32(Index)].Value());
			OutTables.Empty();
			bOutError = true;
			return false;
		}
		PackageChunkIndex[Index] = uint32(ChunkIndex);
	}

	OutNumPackages = NumPackages;
	OutBucketBits = BucketBits;
	return true;
}

////////////////////////////////////////////////////////////////////////////////
class FOnDemandTocWriter::FImpl
{
	using FOnDemandStringEntry		= V1::FOnDemandStringEntry;
	using FOnDemandChunkEntry		= V2::FOnDemandChunkEntry;
	using FOnDemandPartitionEntry	= V2::FOnDemandPartitionEntry;
	using FOnDemandTagSetEntry		= V1::FOnDemandTagSetEntry;

	struct FAttachedChunk
	{
		FIoChunkId	ChunkId;
		FIoBuffer	EncodedChunk;
	};

	struct FContainer
	{
		FIoHash								UTocHash;
		FGuid								EncryptionKeyGuid;
		TUniquePtr<FLargeMemoryWriter>		PartitionAr;
		TArray<FOnDemandPartitionEntry>		Partitions;
		TArray<FIoChunkId>					ChunkIds;
		TArray<FOnDemandChunkEntry>			ChunkEntries;
		TArray<uint32>						BlockSizes;
		TArray<FIoBlockHash>				BlockHashes;
		TArray<FOnDemandTagSetEntry>		TagSets;
		TArray<uint32>						TagSetIndices;
		TArray<FAttachedChunk>				AttachedChunks;
		FIoBuffer							Header;
		FString								Name;
		FIoContainerId						Id;
		uint32								CompressionBlockSize;
		int32								CurrentPartition = INDEX_NONE;
		FName								CompressionFormat = NAME_None;
		uint32								FileContainerFlags = 0;
		EOnDemandContainerEntryFlags		ContainerFlags = EOnDemandContainerEntryFlags::None;
	};

	struct FMetadata
	{
		FString BuildVersion;
		FString TargetPlatform;
		FString HostGroupName;
		FString ChunksDirectory;
	};

public:
	bool IsEmpty() const
	{
		return Containers.IsEmpty();
	}

	void SetMetadata(const FString& BuildVersion, const FString& TargetPlatform)
	{
		Metadata.BuildVersion	= BuildVersion;
		Metadata.TargetPlatform = TargetPlatform;
	}

	void SetHostGroup(const FString& HostGroupName)
	{
		Metadata.HostGroupName = HostGroupName;
	}

	void SetChunksDirectory(const FString& ChunksDirectory)
	{
		Metadata.ChunksDirectory = ChunksDirectory;
	}

	void SetWritePackageLookupTables(bool bWrite)
	{
		bWritePackageLookupTables = bWrite;
	}

	void BeginContainer(
		const FString& ContainerName,
		const FIoContainerId& ContainerId,
		const FIoHash& UTocHash,
		const FGuid& EncryptionKeyGuid,
		uint32 CompressionBlockSize,
		uint32 FileContainerFlags,
		EOnDemandContainerEntryFlags ContainerFlags,
		FIoBuffer ContainerHeader)
	{
		check(CurrentContainer == nullptr);
		const int32 Idx				= Containers.Add();
		CurrentContainer			= &Containers[Idx];

		CurrentContainer->UTocHash				= UTocHash;
		CurrentContainer->EncryptionKeyGuid		= EncryptionKeyGuid;
		CurrentContainer->Header				= ContainerHeader;
		CurrentContainer->Name					= ContainerName;
		CurrentContainer->Id					= ContainerId;
		CurrentContainer->CompressionBlockSize	= CompressionBlockSize;
		CurrentContainer->FileContainerFlags	= FileContainerFlags;
		CurrentContainer->ContainerFlags		= ContainerFlags;
	}

	int32 BeginPartition()
	{
		check(CurrentContainer != nullptr);
		check(CurrentContainer->PartitionAr.IsValid() == false);
		check(CurrentContainer->CurrentPartition == INDEX_NONE);
		CurrentContainer->CurrentPartition = CurrentContainer->Partitions.Num();
		CurrentContainer->Partitions.AddDefaulted();
		CurrentContainer->PartitionAr = MakeUnique<FLargeMemoryWriter>();

		return CurrentContainer->CurrentPartition;
	}

	uint64 AddChunk(
		int32 Partition,
		const FIoChunkId& ChunkId,
		FIoBuffer EncodedChunk,
		TConstArrayView<uint32> BlockSizes,
		TConstArrayView<FIoBlockHash> BlockHashes,
		uint64 RawChunkSize)
	{
		using namespace V2;
		check(CurrentContainer != nullptr);
		check(CurrentContainer->PartitionAr.IsValid());
		check(BlockSizes.Num() == BlockHashes.Num());
		check(ChunkId.IsValid());

		FArchive& Ar = *CurrentContainer->PartitionAr;

		CurrentContainer->ChunkIds.Add(ChunkId);

		FOnDemandChunkEntry& ChunkEntry = CurrentContainer->ChunkEntries.AddDefaulted_GetRef();
		ChunkEntry.Hash					= FOnDemandChunkHash::HashBuffer(EncodedChunk.GetView());
		ChunkEntry.PartitionIndex		= uint32(CurrentContainer->CurrentPartition);
		ChunkEntry.PartitionOffset		= uint32(Ar.Tell());
		ChunkEntry.RawSize				= uint32(RawChunkSize);
		ChunkEntry.EncodedSize			= uint32(EncodedChunk.GetSize());

		// If the chunk only has a single compression block, the size and block hash are encoded into the chunk entry
		const int32 BlockCount = BlockSizes.Num();
		if (BlockCount == 1)
		{
			ChunkEntry.BlockInfo = FOnDemandChunkBlockInfo::FromSizeAndHash(BlockSizes[0], BlockHashes[0]);
		}
		else
		{
			const int32 BlocksOffset = CurrentContainer->BlockSizes.Num();
			ChunkEntry.BlockInfo = FOnDemandChunkBlockInfo::FromOffsetAndCount(BlocksOffset, BlockCount);
			CurrentContainer->BlockSizes.Append(BlockSizes);
			CurrentContainer->BlockHashes.Append(BlockHashes);
		}

		Ar.Serialize(EncodedChunk.GetData(), EncodedChunk.GetSize());
		return uint64(Ar.TotalSize());
	}

	void AddTagSet(FStringView Tag, TConstArrayView<uint32> PackageIndices)
	{
		check(CurrentContainer != nullptr);
		check(!Tag.IsEmpty());
		check(!PackageIndices.IsEmpty());

		FOnDemandTagSetEntry& Entry = CurrentContainer->TagSets.AddDefaulted_GetRef();
		Entry.Tag					= WriteString(Tag);
		Entry.Count					= uint32(PackageIndices.Num());
		Entry.Offset				= uint32(CurrentContainer->TagSetIndices.Num());

		CurrentContainer->TagSetIndices.Append(PackageIndices);
	}

	void AttachChunk(const FIoChunkId& ChunkId, FIoBuffer EncodedChunk)
	{
		check(CurrentContainer != nullptr);
		check(ChunkId.IsValid());
		checkf(CurrentContainer->ChunkIds.Contains(ChunkId), TEXT("Chunk '%s' must be added before it is attached"), *LexToString(ChunkId));
		check(Algo::FindBy(CurrentContainer->AttachedChunks, ChunkId, &FAttachedChunk::ChunkId) == nullptr);

		CurrentContainer->AttachedChunks.Add(FAttachedChunk
		{
			.ChunkId		= ChunkId,
			.EncodedChunk	= MoveTemp(EncodedChunk)
		});
	}

	FIoBuffer EndPartition(int32 Partition, FIoHash& OutHash)
	{
		check(CurrentContainer != nullptr);
		check(CurrentContainer->PartitionAr.IsValid());

		FLargeMemoryWriter& Ar		= *CurrentContainer->PartitionAr;
		const uint64 PartitionSize	= Ar.TotalSize();

		FOnDemandPartitionEntry& PartitionEntry = CurrentContainer->Partitions[Partition];
		FIoBuffer OutPartition(FIoBuffer::AssumeOwnership, Ar.ReleaseOwnership(), PartitionSize);

		PartitionEntry.Hash	= FIoHash::HashBuffer(OutPartition.GetView());
		PartitionEntry.Size	= uint32(OutPartition.GetSize());
		OutHash				= PartitionEntry.Hash;

		CurrentContainer->PartitionAr.Reset();
		CurrentContainer->CurrentPartition = INDEX_NONE;

		return OutPartition;
	}

	void EndContainer(FName CompressionFormat)
	{
		check(CurrentContainer != nullptr);
		CurrentContainer->CompressionFormat = CompressionFormat;
		CurrentContainer = nullptr;
	}

	TIoStatusOr<uint64> Write(FArchive& Ar)
	{
		using namespace UE::IoStore::Serialization::V2;

		if (Containers.IsEmpty())
		{
			return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
				<< TEXT("No container(s) to serialize");
		}

		FName							CompressionFormat = NAME_None;
		TArray<FOnDemandContainerEntry> ContainerEntries;
		FLargeMemoryWriter				ContainerDataAr;
		FLargeMemoryWriter				AttachedChunksAr;
		const int64						ArStart = Ar.Tell();

		for (int32 ContainerIndex = 0; const FContainer& Container : Containers)
		{
			check(Container.ChunkIds.Num() == Container.ChunkEntries.Num());

			TArray<int32> EntryIndices;
			EntryIndices.Reserve(Container.ChunkIds.Num());
			for (int32 Idx = 0; Idx < Container.ChunkIds.Num(); ++Idx)
			{
				EntryIndices.Add(Idx);
			}

			EntryIndices.Sort([&Container](int32 LHS, int32 RHS)
			{
				return Container.ChunkIds[LHS] < Container.ChunkIds[RHS];
			});

			TArray<FIoChunkId>			SortedChunkIds;
			TArray<FOnDemandChunkEntry>	SortedChunkEntries;
			const TArray<uint32>&		BlockSizes = Container.BlockSizes;
			const TArray<FIoBlockHash>&	BlockHashes = Container.BlockHashes;

			SortedChunkIds.Reserve(Container.ChunkIds.Num());
			SortedChunkEntries.Reserve(Container.ChunkIds.Num());
			for (int32 Idx : EntryIndices)
			{
				check(Container.ChunkIds[Idx].IsValid());
				SortedChunkIds.Add(Container.ChunkIds[Idx]);
				SortedChunkEntries.Add(Container.ChunkEntries[Idx]);
			}

			FOnDemandContainerEntry& ContainerEntry = ContainerEntries.AddDefaulted_GetRef();
			ContainerEntry.ContainerId			= Container.Id;
			ContainerEntry.ContainerName		= WriteString(Container.Name);
			ContainerEntry.ContainerHeaderSize	= uint32(Container.Header.GetSize());
			ContainerEntry.EncryptionKeyGuid	= Container.EncryptionKeyGuid;
			ContainerEntry.ChunkCount			= Container.ChunkIds.Num();
			ContainerEntry.BlockCount			= Container.BlockSizes.Num();
			ContainerEntry.BlockSize			= Container.CompressionBlockSize; 
			ContainerEntry.TagSetCount			= Container.TagSets.Num();
			ContainerEntry.TagSetIndicesCount	= Container.TagSetIndices.Num();
			ContainerEntry.UTocHash				= Container.UTocHash;
			ContainerEntry.ContainerFlags		= uint32(Container.ContainerFlags);
			ContainerEntry.FileContainerFlags 	= Container.FileContainerFlags;
			ContainerEntry.PartitionCount		= uint32(Container.Partitions.Num());

			TArray<uint32> PackageLookupTables;
			if (bWritePackageLookupTables && EnumHasAnyFlags(Container.ContainerFlags, EOnDemandContainerEntryFlags::InstallOnDemand))
			{
				uint32 NumPackages = 0;
				uint32 BucketBits = 0;
				FString Reason;
				bool bError = false;
				if (BuildPackageLookupTables(Container.Header, Container.Id, Container.FileContainerFlags, Container.CompressionBlockSize,
					SortedChunkIds, SortedChunkEntries, BlockSizes, PackageLookupTables, NumPackages, BucketBits, Reason, bError))
				{
					ContainerEntry.PackageLookupSize		= IntCastChecked<uint32>(PackageLookupTables.NumBytes());
					ContainerEntry.PackageLookupCount		= NumPackages;
					ContainerEntry.PackageLookupBucketBits	= BucketBits;
					UE_LOGF(LogIas, Display, "Wrote package lookup tables for container '%ls', Packages=%u, BucketBits=%u, Size=%u",
						*Container.Name, NumPackages, BucketBits, ContainerEntry.PackageLookupSize);
				}
				else if (bError)
				{
					UE_LOGF(LogIas, Warning, "No package lookup tables for container '%ls': %ls", *Container.Name, *Reason);
				}
				else
				{
					UE_LOGF(LogIas, Display, "No package lookup tables for container '%ls': %ls", *Container.Name, *Reason);
				}
			}

			// Keep the mapped header 8 byte aligned and the lookup tables 4 byte aligned
			static_assert(sizeof(FOnDemandPartitionEntry) % 4 == 0 && sizeof(FIoChunkId) % 4 == 0 && sizeof(FOnDemandChunkEntry) % 4 == 0
				&& sizeof(FIoBlockHash) % 4 == 0 && sizeof(FOnDemandTagSetEntry) % 4 == 0);
			{
				const int64 ArraysBytes = PackageLookupTables.NumBytes() +
					Container.Partitions.NumBytes() + SortedChunkIds.NumBytes() + SortedChunkEntries.NumBytes() +
					BlockSizes.NumBytes() + BlockHashes.NumBytes() + Container.TagSets.NumBytes() + Container.TagSetIndices.NumBytes();
				const int64 PadBytes = Align(ContainerDataAr.Tell() + ArraysBytes, 8) - (ContainerDataAr.Tell() + ArraysBytes);
				uint8 Zeros[8] = {};
				ContainerDataAr.Serialize(Zeros, PadBytes);
			}
			SerializeArrayData(ContainerDataAr, PackageLookupTables);

			ContainerEntry.DataOffset = IntCastChecked<uint32>(ContainerDataAr.Tell());
			{
				SerializeArrayData(ContainerDataAr, Container.Partitions);
				SerializeArrayData(ContainerDataAr, SortedChunkIds);
				SerializeArrayData(ContainerDataAr, SortedChunkEntries);
				SerializeArrayData(ContainerDataAr, BlockSizes);
				SerializeArrayData(ContainerDataAr, BlockHashes);
				SerializeArrayData(ContainerDataAr, Container.TagSets);
				SerializeArrayData(ContainerDataAr, Container.TagSetIndices);
				ContainerDataAr.Serialize((void*)Container.Header.GetData(), Container.Header.GetSize());
			}
			ContainerEntry.DataSize = IntCastChecked<uint32>(ContainerDataAr.Tell()) - ContainerEntry.DataOffset;

			TArray<FAttachedChunkToWrite> AttachedChunks;
			AttachedChunks.Reserve(Container.AttachedChunks.Num());
			for (const FAttachedChunk& AttachedChunk : Container.AttachedChunks)
			{
				AttachedChunks.Add(FAttachedChunkToWrite
				{
					.ChunkId		= AttachedChunk.ChunkId,
					.EncodedChunk	= AttachedChunk.EncodedChunk.GetView()
				});
			}
			SerializeAttachedChunks(AttachedChunksAr, MoveTemp(AttachedChunks), ContainerEntry);

			if (Container.CompressionFormat != NAME_None)
			{
				check(CompressionFormat == NAME_None || CompressionFormat == Container.CompressionFormat);
				if (CompressionFormat == NAME_None)
				{
					CompressionFormat = Container.CompressionFormat;
				}
			}
		}

		V2::FOnDemandTocHeader Header;
		Header.EpochTimestamp		= FDateTime::Now().ToUnixTimestamp();
		Header.BuildVersion			= WriteString(Metadata.BuildVersion);
		Header.TargetPlatform		= WriteString(Metadata.TargetPlatform);
		Header.ChunksDirectory		= WriteString(Metadata.ChunksDirectory);
		Header.HostGroupName		= WriteString(Metadata.HostGroupName);
		Header.CompressionFormat	= WriteString(CompressionFormat.ToString());
		Header.ContainerCount		= Containers.Num();
		Header.StringTableLen		= Align(StringTableLen, 8);

		const uint64 ContainerDataFileOffset = sizeof(FOnDemandTocHeader) + (sizeof(UTF8CHAR) * Header.StringTableLen) + ContainerEntries.NumBytes();
		TIoStatusOr<uint64> AttachedChunksPadding = FixupAttachedChunkOffsets(ContainerEntries, ContainerDataFileOffset, uint64(ContainerDataAr.TotalSize()));
		if (AttachedChunksPadding.IsOk() == false)
		{
			return AttachedChunksPadding.Status();
		}

		Ar.Serialize(&Header, sizeof(FOnDemandTocHeader));
		{
			const int64 StringTableOffset = Ar.Tell();
			for (const FUtf8String& String : StringTable)
			{
				Ar.Serialize((void*)*String, sizeof(UTF8CHAR) * String.Len());
			}
			{
				uint8 Zeros[8] = {};
				Ar.Serialize(Zeros, int64(Header.StringTableLen) - StringTableLen);
			}
			const int64 StringTableSize = Ar.Tell() - StringTableOffset;

			if (sizeof(UTF8CHAR) * Header.StringTableLen != StringTableSize)
			{
				return FIoStatus(EIoErrorCode::WriteError, TEXT("Unexpected string table size"));
			}
		}
		Ar.Serialize((void*)ContainerEntries.GetData(), ContainerEntries.GetTypeSize() * ContainerEntries.Num());
		Ar.Serialize(ContainerDataAr.GetData(), ContainerDataAr.TotalSize());
		WritePadding(Ar, AttachedChunksPadding.ValueOrDie());
		Ar.Serialize(AttachedChunksAr.GetData(), AttachedChunksAr.TotalSize());

		FOnDemandTocFooter Footer;
		Ar.Serialize(&Footer, sizeof(FOnDemandTocFooter));

		if (Ar.IsError())
		{
			return FIoStatus(EIoErrorCode::WriteError, TEXT("Failed to write TOC"));
		}

		return uint64(Ar.Tell() - ArStart);
	}

private:
	FOnDemandStringEntry WriteString(const FStringView& String)
	{
		if (String.IsEmpty())
		{
			return FOnDemandStringEntry{};
		}

		FUtf8String Utf8String(String);
		if (const FOnDemandStringEntry* ExistingEntry = StringToEntry.Find(Utf8String))
		{
			return *ExistingEntry;
		}
		else
		{
			const FOnDemandStringEntry NewEntry = FOnDemandStringEntry
			{
				.Offset = uint32(StringTableLen),
				.Len	= uint32(Utf8String.Len())
			};

			StringTableLen += Utf8String.Len();
			const int32 Index = StringTable.AddElement(MoveTemp(Utf8String));
			StringToEntry.Add(StringTable[Index], NewEntry);

			return NewEntry;
		}
	}

	using FLookup = TMap<FUtf8StringView, FOnDemandStringEntry>;

	FLookup								StringToEntry;
	TChunkedArray<FUtf8String>			StringTable;
	TChunkedArray<FContainer>			Containers;
	FMetadata							Metadata;
	bool								bWritePackageLookupTables = false;
	FContainer*							CurrentContainer = nullptr;
	int32								StringTableLen = 0;
};

////////////////////////////////////////////////////////////////////////////////
FOnDemandTocWriter::FOnDemandTocWriter()
	: Impl(MakeUnique<FImpl>())
{
}

FOnDemandTocWriter::FOnDemandTocWriter(FOnDemandTocWriter&& Other)
	: Impl(MoveTemp(Other.Impl))
{
}

FOnDemandTocWriter::~FOnDemandTocWriter()
{
}

FOnDemandTocWriter& FOnDemandTocWriter::operator=(FOnDemandTocWriter&& Other)
{
	Impl = MoveTemp(Other.Impl);
	return *this;
}

bool FOnDemandTocWriter::IsEmpty() const
{
	return !Impl.IsValid() || Impl->IsEmpty();
}

void FOnDemandTocWriter::SetMetadata(const FString& BuildVersion, const FString& TargetPlatform)
{
	check(Impl.IsValid());
	Impl->SetMetadata(BuildVersion, TargetPlatform);
}

void FOnDemandTocWriter::SetHostGroup(const FString& HostGroupName)
{
	check(Impl.IsValid());
	Impl->SetHostGroup(HostGroupName);
}

void FOnDemandTocWriter::SetChunksDirectory(const FString& ChunksDirectory)
{
	check(Impl.IsValid());
	Impl->SetChunksDirectory(ChunksDirectory);
}

void FOnDemandTocWriter::SetWritePackageLookupTables(bool bWrite)
{
	check(Impl.IsValid());
	Impl->SetWritePackageLookupTables(bWrite);
}

void FOnDemandTocWriter::BeginContainer(
	const FString& ContainerName,
	const FIoContainerId& ContainerId,
	const FIoHash& UTocHash,
	const FGuid& EncryptionKeyGuid,
	uint32 CompressionBlockSize,
	uint32 FileContainerFlags,
	EOnDemandContainerEntryFlags ContainerFlags,
	FIoBuffer ContainerHeader)
{
	check(Impl.IsValid());
	Impl->BeginContainer(
		ContainerName,
		ContainerId,
		UTocHash,
		EncryptionKeyGuid,
		CompressionBlockSize,
		FileContainerFlags,
		ContainerFlags,
		ContainerHeader);
}

int32 FOnDemandTocWriter::BeginPartition()
{
	check(Impl.IsValid());
	return Impl->BeginPartition();
}

uint64 FOnDemandTocWriter::AddChunk(
	int32 Partition,
	const FIoChunkId& ChunkId,
	FIoBuffer EncodedChunk,
	TConstArrayView<uint32> BlockSizes,
	TConstArrayView<FIoBlockHash> BlockHashes,
	uint64 RawChunkSize)
{
	check(Partition >= 0);
	check(Impl.IsValid());
	return Impl->AddChunk(Partition, ChunkId, EncodedChunk, BlockSizes, BlockHashes, RawChunkSize);
}

void FOnDemandTocWriter::AddTagSet(FStringView Tag, TConstArrayView<uint32> PackageIndices)
{
	check(Impl.IsValid());
	Impl->AddTagSet(Tag, PackageIndices);
}

void FOnDemandTocWriter::AttachChunk(const FIoChunkId& ChunkId, FIoBuffer EncodedChunk)
{
	check(Impl.IsValid());
	Impl->AttachChunk(ChunkId, MoveTemp(EncodedChunk));
}

FIoBuffer FOnDemandTocWriter::EndPartition(int32 Partition, FIoHash& OutHash)
{
	check(Partition >= 0);
	check(Impl.IsValid());
	return Impl->EndPartition(Partition, OutHash);
}

void FOnDemandTocWriter::EndContainer(FName CompressionFormat)
{
	check(Impl.IsValid());
	Impl->EndContainer(CompressionFormat);
}

TIoStatusOr<uint64> FOnDemandTocWriter::Write(FArchive& Ar)
{
	return Impl->Write(Ar);
}

TIoStatusOr<uint64> FOnDemandTocWriter::Write(const FString& Filename)
{
	TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileWriter(*Filename));
	if (Ar.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << Filename << TEXT("'");
	}

	return Impl->Write(*Ar);
}

////////////////////////////////////////////////////////////////////////////////
struct FOnDemandTocPatchWriter::FImpl
{
	V2::FOnDemandTocHeader					Header;
	TArray<UTF8CHAR>						StringTable;
	TArray<V2::FOnDemandContainerEntry>		ContainerEntries;
	FLargeMemoryWriter						ContainerDataAr;
	FLargeMemoryWriter						AttachedChunksAr;
	TArray<FAttachedChunkToWrite>			AttachedChunks;
	TOptional<V2::FOnDemandContainerEntry>	CurrentContainer;
	TArray<V2::FOnDemandPartitionEntry>		PartitionEntries;
	TArray<V2::FOnDemandTagSetEntry>		TagSets;
	TArray<uint32>							TagSetIndices;
	FIoBuffer								ContainerHeader;
	TArray<FIoChunkId>						ChunkIds;
	TArray<V2::FOnDemandChunkEntry>			ChunkEntries;
	TArray<uint32>							BlockSizes;
	TArray<FIoBlockHash>					BlockHashes;
	bool									bBegun = false;
};

////////////////////////////////////////////////////////////////////////////////
FOnDemandTocPatchWriter::FOnDemandTocPatchWriter()
	: Impl(MakeUnique<FImpl>())
{
}

FOnDemandTocPatchWriter::FOnDemandTocPatchWriter(FOnDemandTocPatchWriter&& Other)
	: Impl(MoveTemp(Other.Impl))
{
}

FOnDemandTocPatchWriter::~FOnDemandTocPatchWriter()
{
}

FOnDemandTocPatchWriter& FOnDemandTocPatchWriter::operator=(FOnDemandTocPatchWriter&& Other)
{
	Impl = MoveTemp(Other.Impl);
	return *this;
}

void FOnDemandTocPatchWriter::Begin(const V2::FOnDemandTocReader& Reader)
{
	check(Impl.IsValid());
	check(!Impl->bBegun);
	check(Reader.Header != nullptr && Reader.StringTable != nullptr);

	Impl->Header = *Reader.Header;
	Impl->StringTable.Append(Reader.StringTable, int32(Impl->Header.StringTableLen));
	// An older TOC's string table may leave the container data and headers misaligned
	Impl->StringTable.AddZeroed(int32(Align(Impl->Header.StringTableLen, 8) - Impl->Header.StringTableLen));
	Impl->Header.StringTableLen = Align(Impl->Header.StringTableLen, 8);
	Impl->bBegun = true;
}

void FOnDemandTocPatchWriter::BeginContainer(
	const V2::FOnDemandContainerEntry& ContainerEntry,
	const V2::FOnDemandContainerTocView& ContainerToc)
{
	check(Impl.IsValid());
	check(Impl->bBegun);
	check(!Impl->CurrentContainer.IsSet());

	Impl->CurrentContainer.Emplace(ContainerEntry);
	Impl->CurrentContainer->ContainerFlags |= uint32(EOnDemandContainerEntryFlags::Patch);
	// The patched TOC drops chunks, so lookup tables indexing the source chunk ids are not written
	Impl->CurrentContainer->PackageLookupSize		= 0;
	Impl->CurrentContainer->PackageLookupCount		= 0;
	Impl->CurrentContainer->PackageLookupBucketBits	= 0;
	Impl->PartitionEntries	= TArray<V2::FOnDemandPartitionEntry>(ContainerToc.PartitionEntries);
	Impl->TagSets			= TArray<V2::FOnDemandTagSetEntry>(ContainerToc.TagSets);
	Impl->TagSetIndices		= TArray<uint32>(ContainerToc.TagSetIndices);
	Impl->ContainerHeader	= ContainerToc.ContainerHeaderChunk;
	Impl->ChunkIds.Reset();
	Impl->ChunkEntries.Reset();
	Impl->BlockSizes.Reset();
	Impl->BlockHashes.Reset();
	Impl->AttachedChunks.Reset();
}

void FOnDemandTocPatchWriter::AddAttachedChunk(const FIoChunkId& ChunkId, FMemoryView EncodedChunk)
{
	check(Impl.IsValid());
	check(Impl->CurrentContainer.IsSet());
	check(ChunkId.IsValid());
	Impl->AttachedChunks.Add(FAttachedChunkToWrite
	{
		.ChunkId		= ChunkId,
		.EncodedChunk	= EncodedChunk
	});
}

void FOnDemandTocPatchWriter::AddChunkEntry(
	const FIoChunkId& ChunkId,
	const V2::FOnDemandChunkEntry& ChunkEntry,
	TConstArrayView<uint32> InBlockSizes,
	TConstArrayView<FIoBlockHash> InBlockHashes)
{
	check(Impl.IsValid());
	check(Impl->CurrentContainer.IsSet());
	check(ChunkId.IsValid());
	check(InBlockSizes.Num() == InBlockHashes.Num());

	Impl->ChunkIds.Add(ChunkId);
	V2::FOnDemandChunkEntry& NewEntry = Impl->ChunkEntries.Add_GetRef(ChunkEntry);

	// Single block chunks have the block size and hash encoded in the chunk entry, otherwise the entry
	// references a range in the container block arrays that has to be remapped to the patched arrays.
	if (ChunkEntry.BlockInfo.Offset() != ~uint32(0))
	{
		const uint32 BlockCount = ChunkEntry.BlockInfo.Count();
		check(uint32(InBlockSizes.Num()) == BlockCount);

		NewEntry.BlockInfo = V2::FOnDemandChunkBlockInfo::FromOffsetAndCount(uint32(Impl->BlockSizes.Num()), BlockCount);
		Impl->BlockSizes.Append(InBlockSizes);
		Impl->BlockHashes.Append(InBlockHashes);
	}
	else
	{
		check(InBlockSizes.IsEmpty());
	}
}

void FOnDemandTocPatchWriter::EndContainer()
{
	check(Impl.IsValid());
	check(Impl->CurrentContainer.IsSet());
	check(Impl->ChunkIds.Num() == Impl->ChunkEntries.Num());
	check(Impl->BlockSizes.Num() == Impl->BlockHashes.Num());

	// Sort the entries to enable binary search of chunk IDs.
	{
		TArray<int32> EntryIndices;
		EntryIndices.Reserve(Impl->ChunkIds.Num());
		for (int32 Idx = 0; Idx < Impl->ChunkIds.Num(); ++Idx)
		{
			EntryIndices.Add(Idx);
		}

		EntryIndices.Sort([this](int32 LHS, int32 RHS)
		{
			return Impl->ChunkIds[LHS] < Impl->ChunkIds[RHS];
		});

		TArray<FIoChunkId>				SortedChunkIds;
		TArray<V2::FOnDemandChunkEntry>	SortedChunkEntries;

		SortedChunkIds.Reserve(Impl->ChunkIds.Num());
		SortedChunkEntries.Reserve(Impl->ChunkIds.Num());
		for (int32 Idx : EntryIndices)
		{
			SortedChunkIds.Add(Impl->ChunkIds[Idx]);
			SortedChunkEntries.Add(Impl->ChunkEntries[Idx]);
		}

		Impl->ChunkIds		= MoveTemp(SortedChunkIds);
		Impl->ChunkEntries	= MoveTemp(SortedChunkEntries);
	}

	V2::FOnDemandContainerEntry& NewEntry	= Impl->ContainerEntries.Add_GetRef(*Impl->CurrentContainer);
	NewEntry.PartitionCount					= uint32(Impl->PartitionEntries.Num());
	NewEntry.ChunkCount						= uint32(Impl->ChunkIds.Num());
	NewEntry.BlockCount						= uint32(Impl->BlockSizes.Num());
	NewEntry.TagSetCount					= uint32(Impl->TagSets.Num());
	NewEntry.TagSetIndicesCount				= uint32(Impl->TagSetIndices.Num());
	NewEntry.ContainerHeaderSize			= IntCastChecked<uint32>(Impl->ContainerHeader.GetSize());
	FLargeMemoryWriter& ContainerDataAr		= Impl->ContainerDataAr;
	{
		// Keep the container header 8 byte aligned, as FOnDemandTocWriter does
		const int64 ArraysBytes =
			Impl->PartitionEntries.NumBytes() + Impl->ChunkIds.NumBytes() + Impl->ChunkEntries.NumBytes() +
			Impl->BlockSizes.NumBytes() + Impl->BlockHashes.NumBytes() + Impl->TagSets.NumBytes() + Impl->TagSetIndices.NumBytes();
		const int64 PadBytes = Align(ContainerDataAr.Tell() + ArraysBytes, 8) - (ContainerDataAr.Tell() + ArraysBytes);
		uint8 Zeros[8] = {};
		ContainerDataAr.Serialize(Zeros, PadBytes);
	}
	NewEntry.DataOffset						= IntCastChecked<uint32>(ContainerDataAr.Tell());
	{
		SerializeArrayData(ContainerDataAr, Impl->PartitionEntries);
		SerializeArrayData(ContainerDataAr, Impl->ChunkIds);
		SerializeArrayData(ContainerDataAr, Impl->ChunkEntries);
		SerializeArrayData(ContainerDataAr, Impl->BlockSizes);
		SerializeArrayData(ContainerDataAr, Impl->BlockHashes);
		SerializeArrayData(ContainerDataAr, Impl->TagSets);
		SerializeArrayData(ContainerDataAr, Impl->TagSetIndices);
		ContainerDataAr.Serialize((void*)Impl->ContainerHeader.GetData(), Impl->ContainerHeader.GetSize());
	}
	NewEntry.DataSize = IntCastChecked<uint32>(ContainerDataAr.Tell()) - NewEntry.DataOffset;

	// Attached chunks must have a chunk entry to be decoded at runtime
	Impl->AttachedChunks.RemoveAll([this](const FAttachedChunkToWrite& AttachedChunk)
	{
		return Algo::BinarySearch(Impl->ChunkIds, AttachedChunk.ChunkId) == INDEX_NONE;
	});
	SerializeAttachedChunks(Impl->AttachedChunksAr, MoveTemp(Impl->AttachedChunks), NewEntry);

	Impl->CurrentContainer.Reset();
	Impl->ContainerHeader = FIoBuffer();
	Impl->AttachedChunks.Reset();
}

TIoStatusOr<uint64> FOnDemandTocPatchWriter::Write(FArchive& Ar) const
{
	if (!Impl.IsValid() || !Impl->bBegun)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Begin must be called before writing a patched TOC"));
	}

	if (Impl->CurrentContainer.IsSet())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Cannot write a patched TOC while a container is in progress"));
	}

	const int64 ArStart = Ar.Tell();

	V2::FOnDemandTocHeader OutHeader = Impl->Header;
	OutHeader.ContainerCount = uint32(Impl->ContainerEntries.Num());

	TArray<V2::FOnDemandContainerEntry> ContainerEntries = Impl->ContainerEntries;
	const uint64 ContainerDataFileOffset = sizeof(V2::FOnDemandTocHeader) + Impl->StringTable.NumBytes() + ContainerEntries.NumBytes();
	TIoStatusOr<uint64> AttachedChunksPadding = FixupAttachedChunkOffsets(ContainerEntries, ContainerDataFileOffset, uint64(Impl->ContainerDataAr.TotalSize()));
	if (AttachedChunksPadding.IsOk() == false)
	{
		return AttachedChunksPadding.Status();
	}

	Ar.Serialize(&OutHeader, sizeof(V2::FOnDemandTocHeader));
	Ar.Serialize((void*)Impl->StringTable.GetData(), Impl->StringTable.NumBytes());
	Ar.Serialize((void*)ContainerEntries.GetData(), ContainerEntries.NumBytes());
	Ar.Serialize(Impl->ContainerDataAr.GetData(), Impl->ContainerDataAr.TotalSize());
	WritePadding(Ar, AttachedChunksPadding.ValueOrDie());
	Ar.Serialize(Impl->AttachedChunksAr.GetData(), Impl->AttachedChunksAr.TotalSize());

	FOnDemandTocFooter Footer;
	Ar.Serialize(&Footer, sizeof(FOnDemandTocFooter));

	if (Ar.IsError())
	{
		return FIoStatus(EIoErrorCode::WriteError, TEXT("Failed to write patched TOC"));
	}

	return uint64(Ar.Tell() - ArStart);
}

TIoStatusOr<uint64> FOnDemandTocPatchWriter::Write(const FString& Filename) const
{
	// Write to a temporary file and move it into place when done to avoid leaving a partially
	// written TOC behind on failure, the target file may be the TOC being patched.
	IFileManager&	FileManager = IFileManager::Get();
	const FString	TempFilename = Filename + TEXT(".tmp");

	TUniquePtr<FArchive> Ar(FileManager.CreateFileWriter(*TempFilename));
	if (Ar.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << TempFilename << TEXT("'");
	}

	TIoStatusOr<uint64> Result = Write(*Ar);
	const bool bClosed = Ar->Close();
	Ar.Reset();

	if (Result.IsOk() == false)
	{
		FileManager.Delete(*TempFilename);
		return Result;
	}

	if (bClosed == false)
	{
		FileManager.Delete(*TempFilename);
		return FIoStatusBuilder(EIoErrorCode::WriteError)
			<< TEXT("Failed to write '") << TempFilename << TEXT("'");
	}

	if (FileManager.Move(*Filename, *TempFilename, /*bReplace*/ true) == false)
	{
		FileManager.Delete(*TempFilename);
		return FIoStatusBuilder(EIoErrorCode::WriteError)
			<< TEXT("Failed to move '") << TempFilename << TEXT("' to '") << Filename << TEXT("'");
	}

	return Result;
}

////////////////////////////////////////////////////////////////////////////////
namespace V1
{

////////////////////////////////////////////////////////////////////////////////
EIoContainerFlags FOnDemandContainerTocHeaderView::FileContainerFlags() const
{
	return static_cast<EIoContainerFlags>(ContainerEntry->FileContainerFlags);
}

FUtf8StringView	FOnDemandContainerTocHeaderView::GetString(FOnDemandStringEntry StringEntry) const
{
	return FUtf8StringView(StringTable + StringEntry.Offset, StringEntry.Len);
}

////////////////////////////////////////////////////////////////////////////////
FOnDemandTocReader::FOnDemandTocReader(const FString& InFilename, FIoBuffer InBuffer)
	: Filename(InFilename)
	, Buffer(InBuffer)
{
	Header = reinterpret_cast<const FOnDemandTocHeader*>(Buffer.GetData());
	StringTable = reinterpret_cast<const UTF8CHAR*>(Header + 1);
	ContainerEntries = MakeArrayView(
		reinterpret_cast<const FOnDemandContainerEntry*>(StringTable + Header->StringTableLen), Header->ContainerCount);
}

FUtf8StringView FOnDemandTocReader::GetString(FOnDemandStringEntry StringEntry) const
{
	return FUtf8StringView(StringTable + StringEntry.Offset, StringEntry.Len);
}

TIoStatusOr<FOnDemandContainerTocView> FOnDemandTocReader::ReadContainer(
	const FOnDemandContainerEntry& Container,
	FOnDemandTocStorage& Storage,
	EOnDemandTocReaderOptions Options) const
{
	const FOnDemandContainerEntry* Existing = Algo::FindByPredicate(
		ContainerEntries, [&Container](const FOnDemandContainerEntry& Entry) { return &Entry == &Container; });

	if (Existing == nullptr)
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}

	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();

	const int64 ContainerDataOffset = sizeof(FOnDemandTocHeader)
		+ (Header->StringTableLen * sizeof(UTF8CHAR))
		+ (Header->ContainerCount * sizeof(FOnDemandContainerEntry))
		+ Container.DataOffset;

	const int64 ContainerDataSize = Container.DataSize - Container.ContainerHeaderSize;
	if (ContainerDataSize <= 0)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Unexpected container data size in '")
			<< Filename << TEXT("'");
	}

	const bool bMemoryMap = FPlatformProperties::SupportsMemoryMappedFiles()
		&& EnumHasAnyFlags(Options, EOnDemandTocReaderOptions::MemoryMap);

	if (bMemoryMap)
	{
		FOpenMappedResult OpenResult = Ipf.OpenMappedEx(*Filename);
		if (OpenResult.HasError() == false)
		{
			TUniquePtr<IMappedFileHandle> MappedFile = OpenResult.StealValue();
			TUniquePtr<IMappedFileRegion> Region(MappedFile->MapRegion(ContainerDataOffset, ContainerDataSize));

			if (Region.IsValid())
			{
				Storage = FOnDemandTocStorage(Buffer, MoveTemp(MappedFile), MoveTemp(Region));
			}
		}
	}

	FFileOpenResult OpenResult = Ipf.OpenRead(*Filename, IPlatformFile::EOpenReadFlags::None);
	if (OpenResult.HasError())
	{
		FFileSystemError& Error = OpenResult.GetError();
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << Filename << TEXT("' reason: ")
			<< Error.GetMessage();
	}

	TUniquePtr<IFileHandle> FileHandle = OpenResult.StealValue();
	if (Storage.IsEmpty())
	{
		if (FileHandle->Seek(ContainerDataOffset) == false)
		{
			return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
				<< TEXT("Failed to seek to container data in '") << Filename << TEXT("'");
		}

		FIoBuffer ContainerData(ContainerDataSize);
		if (FileHandle->Read(ContainerData.GetData(), ContainerData.GetSize()) == false)
		{
			return FIoStatusBuilder(EIoErrorCode::ReadError)
				<< TEXT("Failed to read container data in '") << Filename << TEXT("'");
		}

		Storage = FOnDemandTocStorage(Buffer, ContainerData);
	}

	const int64 ContainerHeaderOffset = ContainerDataOffset + ContainerDataSize;
	if (FileHandle->Seek(ContainerHeaderOffset) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
			<< TEXT("Failed to seek to container header in '") << Filename << TEXT("'");
	}

	// The container header is currently copied into a separate buffer
	FIoBuffer ContainerHeaderChunk(Container.ContainerHeaderSize);
	if (FileHandle->Read(ContainerHeaderChunk.GetData(), ContainerHeaderChunk.GetSize()) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container header in '") << Filename << TEXT("'");
	}

	FMemoryView ContainerData = Storage.GetView();
	FOnDemandContainerTocView View;
	View.Header = FOnDemandContainerTocHeaderView(Header, StringTable, &Container);

	View.ChunkIds = MakeArrayView(reinterpret_cast<const FIoChunkId*>(ContainerData.GetData()), Container.ChunkCount);
	ContainerData += View.ChunkIds.NumBytes();

	View.ChunkEntries = MakeArrayView(reinterpret_cast<const FOnDemandChunkEntry*>(ContainerData.GetData()), Container.ChunkCount);
	ContainerData += View.ChunkEntries.NumBytes();

	View.BlockSizes = MakeArrayView(reinterpret_cast<const uint32*>(ContainerData.GetData()), Container.BlockCount);
	ContainerData += View.BlockSizes.NumBytes();

	View.BlockHashes = MakeArrayView(reinterpret_cast<const FIoBlockHash*>(ContainerData.GetData()), Container.BlockCount);
	ContainerData += View.BlockHashes.NumBytes();

	View.TagSets = MakeArrayView(reinterpret_cast<const FOnDemandTagSetEntry*>(ContainerData.GetData()), Container.TagSetCount);
	ContainerData += View.TagSets.NumBytes();

	View.TagSetIndices = MakeArrayView(reinterpret_cast<const uint32*>(ContainerData.GetData()), Container.TagSetIndicesCount);
	ContainerData += View.TagSetIndices.NumBytes();

	if (ContainerData.IsEmpty() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Unexpected container data size in '") << Filename << TEXT("'");
	}

	View.ContainerHeaderChunk = MoveTemp(ContainerHeaderChunk);

	return View;
}

TIoStatusOr<FOnDemandTocReader> FOnDemandTocReader::Read(const FString& Filename)
{
	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();

	FFileOpenResult OpenResult = Ipf.OpenRead(*Filename, IPlatformFile::EOpenReadFlags::None);
	if (OpenResult.HasError())
	{
		FFileSystemError& Error = OpenResult.GetError();
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << Filename << TEXT("' reason: ")
			<< Error.GetMessage();
	}

	TUniquePtr<IFileHandle> FileHandle = OpenResult.StealValue();

	FOnDemandTocHeader Header;
	if (FileHandle->Read(reinterpret_cast<uint8*>(&Header), sizeof(FOnDemandTocHeader)) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC header from '") << Filename << TEXT("'");
	}

	if (Header.Signature.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC signature found in '") << Filename << TEXT("'");
	}

	if (Header.Version.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC version found in '") << Filename << TEXT("'");
	}

	const int64 TotalHeaderSize =
		int64(sizeof(FOnDemandTocHeader)) +
		int64((sizeof(UTF8CHAR) * Header.StringTableLen)) +
		int64((sizeof(FOnDemandContainerEntry) * Header.ContainerCount));

	if ((TotalHeaderSize < int64(sizeof(FOnDemandTocHeader))) || (TotalHeaderSize >= FileHandle->Size()))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("TOC header size greater than file size in '") << Filename << TEXT("'");
	}

	FIoBuffer Buffer(TotalHeaderSize);
	FMutableMemoryView BufferView = Buffer.GetMutableView();
	FMemory::Memcpy(BufferView.GetData(), &Header, sizeof(FOnDemandTocHeader));
	BufferView += sizeof(FOnDemandTocHeader);

	if (FileHandle->Read(reinterpret_cast<uint8*>(BufferView.GetData()), BufferView.GetSize()) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC header from '") << Filename << TEXT("'");
	}

	if (FileHandle->Seek(FileHandle->Size() - int64(sizeof(FOnDemandTocFooter))) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
			<< TEXT("Failed to seek to container TOC footer in '") << Filename << TEXT("'");
	}

	FOnDemandTocFooter Footer;
	if (FileHandle->Read(reinterpret_cast<uint8*>(&Footer), sizeof(FOnDemandTocFooter)) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC footer from '") << Filename << TEXT("'");
	}

	if (Footer.Signature.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC footer signature found in '") << Filename << TEXT("'");
	}

	return FOnDemandTocReader(Filename, Buffer);
}

} // V1 

////////////////////////////////////////////////////////////////////////////////
namespace V2
{

////////////////////////////////////////////////////////////////////////////////
EIoContainerFlags FOnDemandContainerTocHeaderView::FileContainerFlags() const
{
	return static_cast<EIoContainerFlags>(ContainerEntry->FileContainerFlags);
}

FUtf8StringView	FOnDemandContainerTocHeaderView::GetString(FOnDemandStringEntry StringEntry) const
{
	return FUtf8StringView(StringTable + StringEntry.Offset, StringEntry.Len);
}

////////////////////////////////////////////////////////////////////////////////
FOnDemandTocReader::FOnDemandTocReader(const FString& InFilename, FIoBuffer InBuffer)
	: Filename(InFilename)
	, Buffer(InBuffer)
{
	Header = reinterpret_cast<const FOnDemandTocHeader*>(Buffer.GetData());
	StringTable = reinterpret_cast<const UTF8CHAR*>(Header + 1);
	ContainerEntries = MakeArrayView(
		reinterpret_cast<const FOnDemandContainerEntry*>(StringTable + Header->StringTableLen), Header->ContainerCount);
}

FUtf8StringView FOnDemandTocReader::GetString(FOnDemandStringEntry StringEntry) const
{
	return FUtf8StringView(StringTable + StringEntry.Offset, StringEntry.Len);
}

TIoStatusOr<FOnDemandContainerTocView> FOnDemandTocReader::ReadContainer(
	const FOnDemandContainerEntry& Container,
	FOnDemandTocStorage& Storage,
	EOnDemandTocReaderOptions Options) const
{
	const FOnDemandContainerEntry* Existing = Algo::FindByPredicate(
		ContainerEntries, [&Container](const FOnDemandContainerEntry& Entry) { return &Entry == &Container; });

	if (Existing == nullptr)
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}

	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();

	const int64 ContainerDataOffset = sizeof(FOnDemandTocHeader)
		+ (Header->StringTableLen * sizeof(UTF8CHAR))
		+ (Header->ContainerCount * sizeof(FOnDemandContainerEntry))
		+ Container.DataOffset;

	const int64 ContainerDataSize = int64(Container.DataSize) - int64(Container.ContainerHeaderSize);
	if (ContainerDataSize <= 0)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Unexpected container data size in '")
			<< Filename << TEXT("'");
	}

	const bool bMemoryMap = FPlatformProperties::SupportsMemoryMappedFiles()
		&& EnumHasAnyFlags(Options, EOnDemandTocReaderOptions::MemoryMap);
	const bool bMapHeader = FPlatformProperties::SupportsMemoryMappedFiles()
		&& EnumHasAllFlags(Options, EOnDemandTocReaderOptions::MemoryMap | EOnDemandTocReaderOptions::MapContainerHeader);
	const int64 MappedSize = ContainerDataSize + (bMapHeader ? int64(Container.ContainerHeaderSize) : 0);

	// The tables are optional, so malformed ones are dropped rather than failing the read
	int64 PackageLookupSize = 0;
	if (bMapHeader && Container.PackageLookupSize != 0)
	{
		const uint32 BucketBits = Container.PackageLookupBucketBits;
		if (BucketBits == GetPackageLookupBucketBits(Container.PackageLookupCount)
			&& Container.PackageLookupCount > 0
			&& Container.PackageLookupSize == GetPackageLookupSize(Container.PackageLookupCount, BucketBits)
			&& Container.DataOffset >= Container.PackageLookupSize)
		{
			PackageLookupSize = Container.PackageLookupSize;
		}
		else
		{
			UE_LOGF(LogIas, Warning, "Ignoring malformed package lookup tables of container '%ls' in '%ls'",
				*FString(GetString(Container.ContainerName)), *Filename);
		}
	}

	int64 MappedPrefixSize = 0;
	if (bMemoryMap)
	{
		FOpenMappedResult OpenResult = Ipf.OpenMappedEx(*Filename);
		if (OpenResult.HasError() == false)
		{
			TUniquePtr<IMappedFileHandle> MappedFile = OpenResult.StealValue();
			const int64 MapOffset = ContainerDataOffset - PackageLookupSize;
			if (MapOffset >= 0 && MappedFile->GetFileSize() - MapOffset >= PackageLookupSize + MappedSize)
			{
				TUniquePtr<IMappedFileRegion> Region(MappedFile->MapRegion(MapOffset, PackageLookupSize + MappedSize));
				if (Region.IsValid() && Region->GetMappedSize() == PackageLookupSize + MappedSize)
				{
					Storage = FOnDemandTocStorage(Buffer, MoveTemp(MappedFile), MoveTemp(Region));
					MappedPrefixSize = PackageLookupSize;
				}
			}
		}
	}

	FFileOpenResult OpenResult = Ipf.OpenRead(*Filename, IPlatformFile::EOpenReadFlags::None);
	if (OpenResult.HasError())
	{
		FFileSystemError& Error = OpenResult.GetError();
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << Filename << TEXT("' reason: ")
			<< Error.GetMessage();
	}

	TUniquePtr<IFileHandle> FileHandle = OpenResult.StealValue();
	if (Storage.IsEmpty())
	{
		if (FileHandle->Seek(ContainerDataOffset) == false)
		{
			return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
				<< TEXT("Failed to seek to container data in '") << Filename << TEXT("'");
		}

		FIoBuffer ContainerData(ContainerDataSize);
		if (FileHandle->Read(ContainerData.GetData(), ContainerData.GetSize()) == false)
		{
			return FIoStatusBuilder(EIoErrorCode::ReadError)
				<< TEXT("Failed to read container data in '") << Filename << TEXT("'");
		}

		Storage = FOnDemandTocStorage(Buffer, ContainerData);
	}

	const int64 ContainerHeaderOffset = ContainerDataOffset + ContainerDataSize;
	if (FileHandle->Seek(ContainerHeaderOffset) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
			<< TEXT("Failed to seek to container header in '") << Filename << TEXT("'");
	}

	const bool bHeaderMapped = bMapHeader
		&& Storage.StorageType() == FOnDemandTocStorageType::MemoryMapped
		&& Storage.GetView().GetSize() == uint64(MappedPrefixSize + MappedSize);
	FIoBuffer ContainerHeaderChunk;
	if (bHeaderMapped)
	{
		ContainerHeaderChunk = FIoBuffer(FIoBuffer::Wrap, Storage.GetView().RightChop(uint64(MappedPrefixSize + ContainerDataSize)));
	}
	else
	{
		// The container header is currently copied into a separate buffer
		ContainerHeaderChunk = FIoBuffer(Container.ContainerHeaderSize);
		if (FileHandle->Read(ContainerHeaderChunk.GetData(), ContainerHeaderChunk.GetSize()) == false)
		{
			return FIoStatusBuilder(EIoErrorCode::ReadError)
				<< TEXT("Failed to read container header in '") << Filename << TEXT("'");
		}
	}

	FMemoryView ContainerData = Storage.GetView().Mid(uint64(MappedPrefixSize), uint64(ContainerDataSize));
	FOnDemandContainerTocView View;
	View.Header = FOnDemandContainerTocHeaderView(Header, StringTable, &Container);

	if (MappedPrefixSize > 0 && bHeaderMapped && IsAligned(Storage.GetView().GetData(), alignof(uint32)))
	{
		const uint32* Tables = static_cast<const uint32*>(Storage.GetView().GetData());
		const int32 NumBucketStarts = int32((1u << Container.PackageLookupBucketBits) + 1);
		View.PackageBucketStart = MakeArrayView(Tables, NumBucketStarts);
		View.PackageChunkIndex = MakeArrayView(Tables + NumBucketStarts, int32(Container.PackageLookupCount));
		View.PackageBucketBits = Container.PackageLookupBucketBits;
	}

	View.PartitionEntries = MakeArrayView(reinterpret_cast<const FOnDemandPartitionEntry*>(ContainerData.GetData()), Container.PartitionCount);
	ContainerData += View.PartitionEntries.NumBytes();

	View.ChunkIds = MakeArrayView(reinterpret_cast<const FIoChunkId*>(ContainerData.GetData()), Container.ChunkCount);
	ContainerData += View.ChunkIds.NumBytes();

	View.ChunkEntries = MakeArrayView(reinterpret_cast<const FOnDemandChunkEntry*>(ContainerData.GetData()), Container.ChunkCount);
	ContainerData += View.ChunkEntries.NumBytes();

	View.BlockSizes = MakeArrayView(reinterpret_cast<const uint32*>(ContainerData.GetData()), Container.BlockCount);
	ContainerData += View.BlockSizes.NumBytes();

	View.BlockHashes = MakeArrayView(reinterpret_cast<const FIoBlockHash*>(ContainerData.GetData()), Container.BlockCount);
	ContainerData += View.BlockHashes.NumBytes();

	View.TagSets = MakeArrayView(reinterpret_cast<const FOnDemandTagSetEntry*>(ContainerData.GetData()), Container.TagSetCount);
	ContainerData += View.TagSets.NumBytes();

	View.TagSetIndices = MakeArrayView(reinterpret_cast<const uint32*>(ContainerData.GetData()), Container.TagSetIndicesCount);
	ContainerData += View.TagSetIndices.NumBytes();

	if (ContainerData.IsEmpty() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Unexpected container data size in '") << Filename << TEXT("'");
	}

	View.ContainerHeaderChunk = MoveTemp(ContainerHeaderChunk);

	if (EnumHasAnyFlags(Options, EOnDemandTocReaderOptions::ReadAttachedChunks))
	{
		const int64 ContainerDataBaseOffset = ContainerDataOffset - int64(Container.DataOffset);
		const bool bLeaveOnDisk = EnumHasAnyFlags(Options, EOnDemandTocReaderOptions::LeaveAttachedChunksOnDisk);
		if (FIoStatus Status = ReadAttachedChunks(*FileHandle, ContainerDataBaseOffset, Container, bLeaveOnDisk, Storage, View); !Status.IsOk())
		{
			return Status;
		}
	}
	else
	{
		Storage.ResetAttachedChunks();
	}

	return View;
}

FIoStatus FOnDemandTocReader::ReadAttachedChunks(
	IFileHandle& FileHandle,
	int64 ContainerDataBaseOffset,
	const FOnDemandContainerEntry& Container,
	bool bLeaveOnDisk,
	FOnDemandTocStorage& Storage,
	FOnDemandContainerTocView& OutView) const
{
	Storage.ResetAttachedChunks();
	OutView.AttachedChunkEntries		= TConstArrayView<FOnDemandAttachedChunkEntry>();
	OutView.AttachedChunks				= FMemoryView();
	OutView.AttachedChunksFileOffset	= 0;

	if (Container.AttachedChunkCount == 0)
	{
		return FIoStatus::Ok;
	}

	auto Fail = [this, &Storage](EIoErrorCode ErrorCode, const TCHAR* Reason) -> FIoStatus
	{
		Storage.ResetAttachedChunks();
		return FIoStatusBuilder(ErrorCode)
			<< TEXT("Invalid attached chunks in '") << Filename << TEXT("', ") << Reason;
	};

	const uint64 EntryTableSize = uint64(Container.AttachedChunkCount) * sizeof(FOnDemandAttachedChunkEntry);
	if (EntryTableSize > Container.AttachedChunksSize)
	{
		return Fail(EIoErrorCode::CorruptToc, TEXT("unexpected size"));
	}

	const int64 AttachedChunksOffset	= ContainerDataBaseOffset + int64(Container.AttachedChunksOffset);
	const int64 AttachedChunksSize		= int64(Container.AttachedChunksSize);
	if (AttachedChunksOffset + AttachedChunksSize > FileHandle.Size() - int64(sizeof(FOnDemandTocFooter)))
	{
		return Fail(EIoErrorCode::CorruptToc, TEXT("out of bounds"));
	}

	// The section is used in place when the TOC is memory mapped. A section that isn't aligned, from a writer that
	// didn't align it, is read into memory instead so the entry table can be viewed. Chunks left on disk aren't read.
	bool bInPlace = false;
	if (Storage.StorageType() == FOnDemandTocStorageType::MemoryMapped && Storage.MapAttachedChunks(AttachedChunksOffset, AttachedChunksSize))
	{
		bInPlace = IsAligned(Storage.GetAttachedChunksView().GetData(), alignof(FOnDemandAttachedChunkEntry));
	}

	const bool bOnDisk = bInPlace == false && bLeaveOnDisk;
	if (bInPlace == false)
	{
		if (FileHandle.Seek(AttachedChunksOffset) == false)
		{
			return Fail(EIoErrorCode::FileSeekFailed, TEXT("seek failed"));
		}

		const int64 ReadSize = bOnDisk ? int64(EntryTableSize) : AttachedChunksSize;
		FIoBuffer AttachedChunksBuffer{ uint64(ReadSize) };
		if (FileHandle.Read(AttachedChunksBuffer.GetData(), ReadSize) == false)
		{
			return Fail(EIoErrorCode::ReadError, TEXT("read failed"));
		}

		Storage.SetAttachedChunks(MoveTemp(AttachedChunksBuffer));
	}

	const FMemoryView AttachedChunks = Storage.GetAttachedChunksView();
	check(AttachedChunks.GetSize() == (bOnDisk ? EntryTableSize : uint64(AttachedChunksSize)));

	TConstArrayView<FOnDemandAttachedChunkEntry> Entries = MakeArrayView(
		reinterpret_cast<const FOnDemandAttachedChunkEntry*>(AttachedChunks.GetData()), int32(Container.AttachedChunkCount));

	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		const FOnDemandAttachedChunkEntry& Entry = Entries[Index];
		const bool bValidRange	= uint64(Entry.Offset) >= EntryTableSize && uint64(Entry.Offset) + uint64(Entry.Size) <= uint64(AttachedChunksSize);
		const bool bSorted		= Index == 0 || Entries[Index - 1].ChunkId < Entry.ChunkId;
		if (bValidRange == false || bSorted == false || Entry.ChunkId.IsValid() == false)
		{
			return Fail(EIoErrorCode::CorruptToc, TEXT("invalid entry"));
		}
	}

	OutView.AttachedChunkEntries		= Entries;
	OutView.AttachedChunks				= bOnDisk ? FMemoryView() : AttachedChunks;
	OutView.AttachedChunksFileOffset	= AttachedChunksOffset;

	return FIoStatus::Ok;
}

TIoStatusOr<FOnDemandTocReader> FOnDemandTocReader::Read(const FString& Filename)
{
	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();

	FFileOpenResult OpenResult = Ipf.OpenRead(*Filename, IPlatformFile::EOpenReadFlags::None);
	if (OpenResult.HasError())
	{
		FFileSystemError& Error = OpenResult.GetError();
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << Filename << TEXT("' reason: ")
			<< Error.GetMessage();
	}

	TUniquePtr<IFileHandle> FileHandle = OpenResult.StealValue();

	FOnDemandTocHeader Header;
	if (FileHandle->Read(reinterpret_cast<uint8*>(&Header), sizeof(FOnDemandTocHeader)) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC header from '") << Filename << TEXT("'");
	}

	if (Header.Signature.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC signature found in '") << Filename << TEXT("'");
	}

	if (Header.Version.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC version found in '") << Filename << TEXT("'");
	}

	if (Header.Version.Major != uint16(EOnDemandTocMajorVersion::Latest) || Header.Version.Minor != uint16(EOnDemandTocMinorVersion::Latest))
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter)
			<< TEXT("Unsupported TOC version found in '") << Filename << TEXT("'");
	}

	const int64 TotalHeaderSize =
		int64(sizeof(FOnDemandTocHeader)) +
		int64((sizeof(UTF8CHAR) * Header.StringTableLen)) +
		int64((sizeof(FOnDemandContainerEntry) * Header.ContainerCount));

	if ((TotalHeaderSize < int64(sizeof(FOnDemandTocHeader))) || (TotalHeaderSize >= FileHandle->Size()))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("TOC header size greater than file size in '") << Filename << TEXT("'");
	}

	FIoBuffer Buffer(TotalHeaderSize);
	FMutableMemoryView BufferView = Buffer.GetMutableView();
	FMemory::Memcpy(BufferView.GetData(), &Header, sizeof(FOnDemandTocHeader));
	BufferView += sizeof(FOnDemandTocHeader);

	if (FileHandle->Read(reinterpret_cast<uint8*>(BufferView.GetData()), BufferView.GetSize()) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC header from '") << Filename << TEXT("'");
	}

	if (FileHandle->Seek(FileHandle->Size() - int64(sizeof(FOnDemandTocFooter))) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
			<< TEXT("Failed to seek to container TOC footer in '") << Filename << TEXT("'");
	}

	FOnDemandTocFooter Footer;
	if (FileHandle->Read(reinterpret_cast<uint8*>(&Footer), sizeof(FOnDemandTocFooter)) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC footer from '") << Filename << TEXT("'");
	}

	if (Footer.Signature.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC footer signature found in '") << Filename << TEXT("'");
	}

	return FOnDemandTocReader(Filename, Buffer);
}

} // V2

} // UE::IoStore::Serialization

////////////////////////////////////////////////////////////////////////////////
FStringBuilderBase& operator<<(FStringBuilderBase& Sb, UE::IoStore::Serialization::EOnDemandContainerEntryFlags Flags)
{
	using namespace UE::IoStore::Serialization;

	static const TCHAR* FlagText[]
	{
		TEXT("None"),
		TEXT("InstallOnDemand"),
		TEXT("StreamOnDemand"),
		TEXT("Patch"),
	};

	if (Flags == EOnDemandContainerEntryFlags::None)
	{
		Sb << FlagText[0];
		return Sb;
	}

	constexpr uint32 BitCount = 1 + FMath::CountTrailingZeros(
		static_cast<std::underlying_type_t<EOnDemandContainerEntryFlags>>(EOnDemandContainerEntryFlags::Last));
	static_assert(UE_ARRAY_COUNT(FlagText) == BitCount + 1, "Please update flag text list");

	for (int32 Idx = 0; Idx < BitCount; ++Idx)
	{
		const EOnDemandContainerEntryFlags FlagToTest = static_cast<EOnDemandContainerEntryFlags>(1 << Idx);
		if (EnumHasAnyFlags(Flags, FlagToTest))
		{
			if (Sb.Len())
			{
				Sb << TEXT("|");
			}
			Sb << FlagText[Idx + 1];
		}
	}

	return Sb;
}

////////////////////////////////////////////////////////////////////////////////
FString LexToString(UE::IoStore::Serialization::EOnDemandContainerEntryFlags Flags)
{
	TStringBuilder<128> Sb;
	Sb << Flags;
	return FString::ConstructFromPtrSize(Sb.ToString(), Sb.Len());
}


#if WITH_IOSTORE_ONDEMAND_TESTS

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "TestHarness.h"

TEST_CASE("IoStore::OnDemand::ContainerToc::PackageLookupTables", "[IoStoreOnDemand]")
{
	using namespace UE::IoStore::Serialization;

	const FIoContainerId ContainerId = FIoContainerId::FromName(FName(TEXT("PackageLookupTablesTest")));
	TArray<FPackageId> PackageIds;
	for (uint64 Index = 1; Index <= 1000; ++Index)
	{
		PackageIds.Add(FPackageId::FromValue(Index * 0x9E3779B97F4A7C15ull));
	}
	PackageIds.Sort();

	FIoContainerHeader Header;
	Header.ContainerId = ContainerId;
	Header.PackageIds = PackageIds;
	Header.StoreEntries.SetNumZeroed(PackageIds.Num() * int32(sizeof(FFilePackageStoreEntry)));
	FLargeMemoryWriter HeaderAr(0, true);
	HeaderAr << Header;
	const FIoBuffer HeaderBuffer(FIoBuffer::Clone, HeaderAr.GetData(), uint64(HeaderAr.TotalSize()));

	auto WriteToc = [&ContainerId, &PackageIds, &HeaderBuffer](bool bWriteTables, const FString& Filename)
	{
		FOnDemandTocWriter Writer;
		Writer.SetMetadata(TEXT("Test"), TEXT("Test"));
		Writer.SetWritePackageLookupTables(bWriteTables);
		Writer.BeginContainer(TEXT("Test"), ContainerId, FIoHash::Zero, FGuid(), 64 << 10, 0, EOnDemandContainerEntryFlags::InstallOnDemand, HeaderBuffer);
		const int32 Partition = Writer.BeginPartition();
		auto AddRawChunk = [&Writer, Partition](const FIoChunkId& ChunkId, FIoBuffer Data)
		{
			const uint32 BlockSizes[] = { uint32(Data.GetSize()) };
			const FIoBlockHash BlockHashes[] = { 0 };
			Writer.AddChunk(Partition, ChunkId, Data, BlockSizes, BlockHashes, Data.GetSize());
		};
		AddRawChunk(CreateContainerHeaderChunkId(ContainerId), HeaderBuffer);
		const uint8 Byte = 1;
		for (const FPackageId& PackageId : PackageIds)
		{
			AddRawChunk(CreatePackageDataChunkId(PackageId), FIoBuffer(FIoBuffer::Clone, &Byte, 1));
		}
		FIoHash PartitionHash;
		Writer.EndPartition(Partition, PartitionHash);
		Writer.EndContainer(NAME_None);
		return Writer.Write(Filename).IsOk();
	};

	auto ReadTables = [](const FString& Filename, V2::EOnDemandTocReaderOptions Options, V2::FOnDemandContainerTocView& OutView, FOnDemandTocStorage& OutStorage)
	{
		TIoStatusOr<V2::FOnDemandTocReader> Reader = V2::FOnDemandTocReader::Read(Filename);
		REQUIRE(Reader.IsOk());
		REQUIRE(Reader.ValueOrDie().Containers().Num() == 1);
		TIoStatusOr<V2::FOnDemandContainerTocView> View = Reader.ValueOrDie().ReadContainer(Reader.ValueOrDie().Containers()[0], OutStorage, Options);
		REQUIRE(View.IsOk());
		OutView = View.ConsumeValueOrDie();
	};

	const FString Filename = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("PackageLookupTables"), TEXT(".uondemandtoc"));
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*Filename);
	};

	SECTION("mapped tables index the header PackageIds and sorted chunk ids")
	{
		REQUIRE(WriteToc(true, Filename));
		V2::FOnDemandContainerTocView View;
		FOnDemandTocStorage Storage;
		ReadTables(Filename, V2::EOnDemandTocReaderOptions::MemoryMap | V2::EOnDemandTocReaderOptions::MapContainerHeader, View, Storage);
		if (FPlatformProperties::SupportsMemoryMappedFiles())
		{
			const uint32 BucketBits = V2::GetPackageLookupBucketBits(uint32(PackageIds.Num()));
			REQUIRE(View.PackageBucketBits == BucketBits);
			REQUIRE(View.PackageBucketStart.Num() == (1 << BucketBits) + 1);
			REQUIRE(View.PackageChunkIndex.Num() == PackageIds.Num());
			CHECK(View.PackageBucketStart.Last() == uint32(PackageIds.Num()));
			for (int32 Index = 0; Index < PackageIds.Num(); ++Index)
			{
				const uint32 Bucket = uint32(PackageIds[Index].Value() >> (64 - BucketBits));
				CHECK(uint32(Index) >= View.PackageBucketStart[Bucket]);
				CHECK(uint32(Index) < View.PackageBucketStart[Bucket + 1]);
				CHECK(View.ChunkIds[View.PackageChunkIndex[Index]] == CreatePackageDataChunkId(PackageIds[Index]));
			}
			CHECK(View.ChunkIds.Num() == PackageIds.Num() + 1);
			CHECK(View.ContainerHeaderChunk.GetSize() == HeaderBuffer.GetSize());
			CHECK(FMemory::Memcmp(View.ContainerHeaderChunk.GetData(), HeaderBuffer.GetData(), HeaderBuffer.GetSize()) == 0);
		}
	}

	SECTION("readers that do not map the header skip the tables")
	{
		REQUIRE(WriteToc(true, Filename));
		V2::FOnDemandContainerTocView View;
		FOnDemandTocStorage Storage;
		ReadTables(Filename, V2::EOnDemandTocReaderOptions::None, View, Storage);
		CHECK(View.PackageBucketStart.IsEmpty());
		CHECK(View.PackageChunkIndex.IsEmpty());
		CHECK(View.ChunkIds.Num() == PackageIds.Num() + 1);
	}

	SECTION("TOCs written without tables read as before")
	{
		REQUIRE(WriteToc(false, Filename));
		V2::FOnDemandContainerTocView View;
		FOnDemandTocStorage Storage;
		ReadTables(Filename, V2::EOnDemandTocReaderOptions::MemoryMap | V2::EOnDemandTocReaderOptions::MapContainerHeader, View, Storage);
		CHECK(View.PackageBucketStart.IsEmpty());
		CHECK(View.ChunkIds.Num() == PackageIds.Num() + 1);
	}
}

#endif
