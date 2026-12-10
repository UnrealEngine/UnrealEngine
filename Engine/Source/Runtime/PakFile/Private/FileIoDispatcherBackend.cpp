// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FileIoDispatcherBackend.h"

#include "Algo/BinarySearch.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/BitArray.h"
#include "HAL/CriticalSection.h"
#include "HAL/Platform.h"
#include "HAL/PlatformFileManager.h"
#include "IO/IoAllocators.h"
#include "IO/IoChunkId.h"
#include "IO/IoChunkEncoding.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoContainerId.h"
#include "IO/IoDebugCommands.h"
#include "IO/IoDispatcher.h"
#include "IO/IoDispatcherBackend.h"
#include "IO/IoOffsetLength.h"
#include "IO/IoStatus.h"
#include "IO/IoStore.h"
#include "IO/PlatformIoDispatcher.h"
#include "Math/NumericLimits.h"
#include "Memory/MemoryView.h"
#include "Misc/EncryptionKeyManager.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/PathViews.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/SecureHash.h"
#include "Misc/StringBuilder.h"
#include "IoStoreDebugInfoProvider.h"
#include "IoStoreSharedMappedFileRegion.h"
#include "Serialization/MemoryReader.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

namespace UE::IoStore
{

////////////////////////////////////////////////////////////////////////////////
namespace Config
{

float FileIoStoreUnmountTimeOutSeconds = 10.0f;
static FAutoConsoleVariableRef CVar_UnmountTimeOutSeconds(
	TEXT("fileiostore.UnmountTimeOutSeconds"),
	FileIoStoreUnmountTimeOutSeconds,
	TEXT("Max time to wait for pending I/O requests before unmounting a container.")
);

} // namespace Config

////////////////////////////////////////////////////////////////////////////////
class FMappedFileProxy final
	: public IMappedFileHandle
{
public:
	FMappedFileProxy(TSharedPtr<IMappedFileHandle> InSharedMappedFileHandle, uint64 InFileSize, int64 InBlockOffset)
		: IMappedFileHandle(InFileSize)
		, SharedMappedFileHandle(MoveTemp(InSharedMappedFileHandle))
		, BlockOffset(InBlockOffset)
	{
		check(SharedMappedFileHandle.IsValid());
	}

	virtual ~FMappedFileProxy() { }

	virtual IMappedFileRegion* MapRegion(int64 Offset = 0, int64 BytesToMap = MAX_int64, FFileMappingFlags Flags = EMappedFileFlags::ENone) override
	{
		const int64 OffsetInPartition = BlockOffset + Offset;
		TUniquePtr<IMappedFileRegion> Region(SharedMappedFileHandle->MapRegion(OffsetInPartition, BytesToMap, Flags));
		if (!Region.IsValid())
		{
			return nullptr;
		}

		// The region must keep the shared handle alive by itself: it outlives this proxy, and the
		// partition that owns the handle is destroyed when the container is unmounted.
		return new UE::IoStore::Private::FSharedMappedFileRegion(SharedMappedFileHandle, MoveTemp(Region));
	}
private:
	TSharedPtr<IMappedFileHandle> SharedMappedFileHandle;
	const int64 BlockOffset;
};

////////////////////////////////////////////////////////////////////////////////
struct FChunkLookup
{
	const FIoOffsetAndLength*	Find(const FIoChunkId& ChunkId, EIoStoreTocPatchFlags& OutPatchFlags) const;
	void						GetDeletedChunkIds(TArray<FIoChunkId>& Out) const;
#if !UE_BUILD_SHIPPING
	void						GetChunkIds(TArray<FIoChunkId>& Out);
#endif

	enum class EType : uint8
	{
		Default,
		Perfect
	};

	struct FPerfectHashMap
	{
		TConstArrayView<int32>				ChunkHashSeeds;
		TConstArrayView<FIoChunkId>			ChunkIds;
		TConstArrayView<FIoOffsetAndLength>	Offsets;
		TBitArray<>							DeletedSlots;
	};

	struct FChunkEntry
	{
		FIoOffsetAndLength					OffsetLength;
		EIoStoreTocPatchFlags				PatchFlags = EIoStoreTocPatchFlags::None;
	};

	FPerfectHashMap							PerfectMap;
	TMap<FIoChunkId, FChunkEntry>			DefaultMap;
	EType									Type = EType::Default;
};

////////////////////////////////////////////////////////////////////////////////
const FIoOffsetAndLength* FChunkLookup::Find(const FIoChunkId& ChunkId, EIoStoreTocPatchFlags& OutPatchFlags) const
{
	OutPatchFlags = EIoStoreTocPatchFlags::None;

	auto FindInDefaultMap = [this, &ChunkId, &OutPatchFlags]() -> const FIoOffsetAndLength*
	{
		if (const FChunkEntry* Entry = DefaultMap.Find(ChunkId))
		{
			OutPatchFlags = Entry->PatchFlags;
			return EnumHasAnyFlags(OutPatchFlags, EIoStoreTocPatchFlags::Deleted) ? nullptr : &Entry->OffsetLength;
		}
		return nullptr;
	};

	if (Type == EType::Default)
	{
		return FindInDefaultMap();
	}

	// See FIoStoreWriterImpl::GeneratePerfectHashes
	const uint32 ChunkCount = PerfectMap.ChunkIds.Num();
	if (ChunkCount == 0)
	{
		return nullptr;
	}

	const uint32 SeedCount	= PerfectMap.ChunkHashSeeds.Num();
	uint32 SeedIndex		= FIoStoreTocResource::HashChunkIdWithSeed(0, ChunkId) % SeedCount;
	const int32 Seed		= PerfectMap.ChunkHashSeeds[SeedIndex];

	if (Seed == 0)
	{
		return nullptr;
	}

	uint32 Slot = MAX_uint32;
	if (Seed < 0)
	{
		const uint32 SeedAsIndex = static_cast<uint32>(-Seed - 1);
		if (SeedAsIndex < ChunkCount)
		{
			Slot = static_cast<uint32>(SeedAsIndex);
		}
		else
		{
			// Entry without perfect hash
			return FindInDefaultMap();
		}
	}
	else
	{
		Slot = FIoStoreTocResource::HashChunkIdWithSeed(static_cast<uint32>(Seed), ChunkId) % ChunkCount;
	}

	if (PerfectMap.ChunkIds[Slot] == ChunkId)
	{
		if (PerfectMap.DeletedSlots.IsEmpty() == false && PerfectMap.DeletedSlots[Slot])
		{
			OutPatchFlags = EIoStoreTocPatchFlags::Deleted;
			return nullptr;
		}
		return &PerfectMap.Offsets[Slot];
	}

	return nullptr;
};

void FChunkLookup::GetDeletedChunkIds(TArray<FIoChunkId>& Out) const
{
	if (Type == EType::Perfect)
	{
		if (PerfectMap.DeletedSlots.IsEmpty() == false)
		{
			for (int32 Slot = 0; Slot < PerfectMap.ChunkIds.Num(); ++Slot)
			{
				if (PerfectMap.DeletedSlots[Slot])
				{
					Out.Add(PerfectMap.ChunkIds[Slot]);
				}
			}
		}
		return;
	}

	for (const TPair<FIoChunkId, FChunkEntry>& Kv : DefaultMap)
	{
		if (EnumHasAnyFlags(Kv.Value.PatchFlags, EIoStoreTocPatchFlags::Deleted))
		{
			Out.Add(Kv.Key);
		}
	}
}

#if !UE_BUILD_SHIPPING
void FChunkLookup::GetChunkIds(TArray<FIoChunkId>& Out)
{
	if (Type == EType::Default)
	{
		Out.Reserve(Out.Num() + DefaultMap.Num());
		for (const TPair<FIoChunkId, FChunkEntry>& Kv : DefaultMap)
		{
			if (EnumHasAnyFlags(Kv.Value.PatchFlags, EIoStoreTocPatchFlags::Deleted) == false)
			{
				Out.Add(Kv.Key);
			}
		}
	}
	else if (PerfectMap.DeletedSlots.IsEmpty())
	{
		Out.Append(PerfectMap.ChunkIds);
	}
	else
	{
		Out.Reserve(Out.Num() + PerfectMap.ChunkIds.Num());
		for (int32 Slot = 0; Slot < PerfectMap.ChunkIds.Num(); ++Slot)
		{
			if (PerfectMap.DeletedSlots[Slot] == false)
			{
				Out.Add(PerfectMap.ChunkIds[Slot]);
			}
		}
	}
}
#endif

////////////////////////////////////////////////////////////////////////////////
struct FContainer;

struct FContainerPartition
{
	explicit FContainerPartition(FContainer& InContainer)
		: Container(InContainer)
	{
	}

	FContainer&						Container;
	FString							Filename;
	FIoFileHandle					FileHandle;
	uint64							FileSize = 0;
	// Shared rather than unique: regions mapped out of this handle hold their own references and
	// can outlive the partition, which is destroyed when the container is unmounted.
	TSharedPtr<IMappedFileHandle>	MappedFileHandle;
	bool							bOpenMappedFailed = false;
	UE::FMutex						MappedFileHandleMutex;
};

////////////////////////////////////////////////////////////////////////////////
static TSharedPtr<IMappedFileHandle> GetOrCreateMappedFileHandle(FContainerPartition& Partition)
{
	UE::TUniqueLock Lock(Partition.MappedFileHandleMutex);
	if (Partition.MappedFileHandle.IsValid() == false && Partition.bOpenMappedFailed == false)
	{
		IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();
		if (FOpenMappedResult Result = Ipf.OpenMappedEx2(*Partition.Filename); !Result.HasError())
		{
			Partition.MappedFileHandle = MakeShareable(Result.StealValue().Release());
		}
		else
		{
			Partition.bOpenMappedFailed = true;
			UE_LOGF(LogIoStore, Error, "Failed to memory map container file, Filename='%ls', Reason='%ls'", *Partition.Filename, *Result.GetError().GetMessage());
		}
	}
	return Partition.MappedFileHandle;
}

////////////////////////////////////////////////////////////////////////////////
struct FContainer
{
	static TIoStatusOr<TUniquePtr<FContainer>>			Open(const TCHAR* Filename, int32 MountOrder, uint32 InstanceId, bool bReadsSoftRefs, bool bFilesOnly, FIoContainerHeader& OutContainerHeader);
	FContainerPartition&								GetPartition(uint64 Offset, uint64& OutPartitionOffset, int32* OutIndex = nullptr);
	uint64												GetAllocatedSize() const;

	FIoStoreTocResourceStorage							TocStorage;
	FAES::FAESKey										EncryptionKey;
	FChunkLookup										ChunkLookup;
	TArray<FContainerPartition>							Partitions;
	TArray<FName>										CompressionMethods;
	TConstArrayView<FIoStoreTocCompressedBlockEntry>	CompressionBlocks;
	TConstArrayView<FSHAHash>							CompressionBlockHashes;
	EIoEncryptionMethod									EncryptionMethod = EIoEncryptionMethod::None;
	TConstArrayView<FIoStoreEncryptionIV>				EncryptionIVs;
	FString												BaseFilePath;
	FIoContainerId										ContainerId;
	uint64												PartitionSize = 0;
	uint64												CompressionBlockSize = 0;
	EIoContainerFlags									ContainerFlags;
	int32												MountOrder = MAX_int32;
	uint32												InstanceId = 0;
	std::atomic_int32_t									ActiveReadCount{0};
	bool												bUnloading = false;
};

using FUniqueContainer = TUniquePtr<FContainer>;

////////////////////////////////////////////////////////////////////////////////
TIoStatusOr<TUniquePtr<FContainer>>	FContainer::Open(
	const TCHAR* Filename,
	int32 MountOrder,
	uint32 InstanceId,
	bool bReadSoftRefs,
	bool bFilesOnly,
	FIoContainerHeader& OutContainerHeader)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/IODispatcher"));
	TRACE_CPUPROFILER_EVENT_SCOPE(ReadContainerHeader);

	FString BaseFilePath = FString(FPathViews::GetBaseFilenameWithPath(Filename));

	TStringBuilder<256> Sb;

	Sb << BaseFilePath << TEXT(".utoc");

	FIoStoreTocResourceView		TocView;
	FIoStoreTocResourceStorage	TocStorage;

	FIoStatus Status = FIoStoreTocResourceView::Read(Sb.ToString(), EIoStoreTocReadOptions::Default, TocView, TocStorage);
	if (Status.IsOk() == false)
	{
		return Status;
	}

	FUniqueContainer Container = MakeUnique<FContainer>();

	if (EnumHasAnyFlags(TocView.Header.ContainerFlags, EIoContainerFlags::Encrypted))
	{
		if (FEncryptionKeyManager::Get().TryGetKey(TocView.Header.EncryptionKeyGuid, Container->EncryptionKey) == false)
		{
			return FIoStatus(EIoErrorCode::InvalidEncryptionKey);
		}

		FIoStatus DecryptStatus = TocView.DecryptSections(Container->EncryptionKey, TocStorage);

		if (!DecryptStatus.IsOk())
		{
			return DecryptStatus;
		}
	}

	Container->TocStorage				= MoveTemp(TocStorage);
	Container->BaseFilePath				= BaseFilePath;
	Container->PartitionSize			= TocView.Header.PartitionSize;
	Container->CompressionMethods		= MoveTemp(TocView.CompressionMethods);
	Container->CompressionBlockSize		= TocView.Header.CompressionBlockSize;
	Container->CompressionBlocks		= MoveTemp(TocView.CompressionBlocks);
	Container->CompressionBlockHashes	= MoveTemp(TocView.ChunkBlockSignatures);
	Container->EncryptionMethod			= TocView.Header.EncryptionMethod;
	Container->EncryptionIVs			= MoveTemp(TocView.EncryptionIVs);
	Container->ContainerFlags			= TocView.Header.ContainerFlags;
	Container->ContainerId				= TocView.Header.ContainerId;
	Container->MountOrder				= MountOrder;
	Container->InstanceId				= InstanceId;

	// Parse lookup table information
	// NOTE: Patching container TOC file(s) relies on the higher level system to provide the correct mount order.
	const bool bHasPatchFlags = TocView.PatchFlags.Num() == TocView.ChunkIds.Num();

	if (bFilesOnly)
	{
		// Ignoring perfect hashing and memory map support when only mounting file(s)
		for (uint32 ChunkIndex = 0; ChunkIndex < TocView.Header.TocEntryCount; ++ChunkIndex)
		{
			const FIoChunkId& ChunkId = TocView.ChunkIds[ChunkIndex];
			if (ChunkId.GetChunkType() != EIoChunkType::ExternalFile)
			{
				continue;
			}

			Container->ChunkLookup.DefaultMap.Add(ChunkId, FChunkLookup::FChunkEntry
			{
				.OffsetLength	= TocView.ChunkOffsetLengths[ChunkIndex],
				.PatchFlags		= bHasPatchFlags ? TocView.PatchFlags[ChunkIndex] : EIoStoreTocPatchFlags::None
			});
		}
		Container->ChunkLookup.Type	= FChunkLookup::EType::Default;
	}
	else if (TocView.ChunkPerfectHashSeeds.IsEmpty() == false)
	{
		for (int32 ChunkIndex : TocView.ChunkIndicesWithoutPerfectHash)
		{
			const FIoChunkId&			ChunkId = TocView.ChunkIds[ChunkIndex];
			const FIoOffsetAndLength&	OffsetLength = TocView.ChunkOffsetLengths[ChunkIndex];
			const EIoStoreTocPatchFlags	PatchFlags = bHasPatchFlags ? TocView.PatchFlags[ChunkIndex] : EIoStoreTocPatchFlags::None;

			Container->ChunkLookup.DefaultMap.Add(ChunkId, FChunkLookup::FChunkEntry
			{
				.OffsetLength	= OffsetLength,
				.PatchFlags		= PatchFlags
			});
		}

		if (bHasPatchFlags)
		{
			// The writer lays out the patch flags in perfect hash slot order, see FIoStoreWriterImpl::GeneratePerfectHashes
			TBitArray<>& DeletedSlots = Container->ChunkLookup.PerfectMap.DeletedSlots;
			for (int32 Slot = 0; Slot < TocView.PatchFlags.Num(); ++Slot)
			{
				if (EnumHasAnyFlags(TocView.PatchFlags[Slot], EIoStoreTocPatchFlags::Deleted))
				{
					if (DeletedSlots.IsEmpty())
					{
						DeletedSlots.Init(false, TocView.PatchFlags.Num());
					}
					DeletedSlots[Slot] = true;
				}
			}
		}

		Container->ChunkLookup.PerfectMap.ChunkHashSeeds	= MoveTemp(TocView.ChunkPerfectHashSeeds);
		Container->ChunkLookup.PerfectMap.Offsets			= MoveTemp(TocView.ChunkOffsetLengths);
		Container->ChunkLookup.PerfectMap.ChunkIds			= MoveTemp(TocView.ChunkIds);
		Container->ChunkLookup.Type							= FChunkLookup::EType::Perfect;
	}
	else
	{
		for (uint32 ChunkIndex = 0; ChunkIndex < TocView.Header.TocEntryCount; ++ChunkIndex)
		{
			const FIoChunkId&			ChunkId = TocView.ChunkIds[ChunkIndex];
			const FIoOffsetAndLength&	OffsetLength = TocView.ChunkOffsetLengths[ChunkIndex];
			const EIoStoreTocPatchFlags	PatchFlags = bHasPatchFlags ? TocView.PatchFlags[ChunkIndex] : EIoStoreTocPatchFlags::None;

			Container->ChunkLookup.DefaultMap.Add(ChunkId, FChunkLookup::FChunkEntry
			{
				.OffsetLength	= OffsetLength,
				.PatchFlags		= PatchFlags
			});
		}
		Container->ChunkLookup.Type	= FChunkLookup::EType::Default;
	}

	// Open partition file handles 
	Container->Partitions.Reserve(TocView.Header.PartitionCount);
	for (uint32 PartitionIndex = 0; PartitionIndex < TocView.Header.PartitionCount; PartitionIndex++)
	{
		FContainerPartition& Part = Container->Partitions.Emplace_GetRef(*Container);

		Sb.Reset();
		Sb << BaseFilePath;
		if (PartitionIndex > 0)
		{
			Sb.Appendf(TEXT("_s%d"), PartitionIndex);
		}
		Sb.Append(TEXT(".ucas"));

		EIoOpenFileReadFlags Flags = EIoOpenFileReadFlags::None;
		if (EnumHasAnyFlags(Container->ContainerFlags, EIoContainerFlags::Encrypted))
		{
			Flags |= EIoOpenFileReadFlags::Encrypted;
		}
		if (EnumHasAnyFlags(Container->ContainerFlags, EIoContainerFlags::Signed))
		{
			Flags |= EIoOpenFileReadFlags::Signed;
		}

		const FIoOpenFileReadParams Params
		{
			.CompressionMethods	= Container->CompressionMethods,
			.Flags				= Flags
		};

		FIoFileStat FileStats;
		TIoStatusOr<FIoFileHandle> Handle = FPlatformIoDispatcher::Get().OpenFileRead(
			Sb.ToString(),
			Params,
			&FileStats);

		if (Handle.IsOk() == false)
		{
			return Handle.Status();
		}

		Part.Filename	= Sb.ToString();
		Part.FileHandle = Handle.ConsumeValueOrDie();
		Part.FileSize	= FileStats.FileSize;
	}

	if (EnumHasAnyFlags(Container->ContainerFlags, EIoContainerFlags::Patch))
	{
		TArray<FIoChunkId> DeletedChunkIds;
		Container->ChunkLookup.GetDeletedChunkIds(DeletedChunkIds);
		OutContainerHeader = FIoContainerHeader::CreatePatch(Container->ContainerId, DeletedChunkIds);
		return Container;
	}

	// Read the container header information 
	const FIoChunkId HeaderChunkId				= CreateContainerHeaderChunkId(Container->ContainerId);
	EIoStoreTocPatchFlags HeaderPatchFlags;
	const FIoOffsetAndLength* OffsetAndLength	= Container->ChunkLookup.Find(HeaderChunkId, HeaderPatchFlags);

	// Deserialize the container header
	if (OffsetAndLength != nullptr)
	{
		const uint32 FirstBlock		= uint32(OffsetAndLength->GetOffset() / Container->CompressionBlockSize);
		const uint32 LastBlock		= uint32((OffsetAndLength->GetOffset() + OffsetAndLength->GetLength() - 1) / Container->CompressionBlockSize);
		uint64 EncodedSize			= 0;

		FName CompressionMethod = NAME_None;
		TArray<uint32> BlockSizes;
		BlockSizes.Reserve((LastBlock - FirstBlock) + 1);

		for (uint32 Idx = FirstBlock; Idx <= LastBlock; ++Idx)
		{
			const FIoStoreTocCompressedBlockEntry& Block	= Container->CompressionBlocks[Idx];
			const FName BlockCompressionMethod				= Container->CompressionMethods[Block.GetCompressionMethodIndex()];
			const uint32 EncodedBlockSize					= Block.GetCompressedSize();

			if (BlockCompressionMethod != NAME_None)
			{
				ensure(CompressionMethod == NAME_None || CompressionMethod == BlockCompressionMethod);
				CompressionMethod = BlockCompressionMethod;
			}

			BlockSizes.Add(EncodedBlockSize);
			EncodedSize += Align(EncodedBlockSize, FAES::AESBlockSize); // Size on disk is always aligned to AES block size
		}

		uint64 PartitionOffset	= MAX_uint64;
		int32 PartitionIndex	= INDEX_NONE;

		FContainerPartition& Partition = Container->GetPartition(
			Container->CompressionBlocks[FirstBlock].GetOffset(),
			PartitionOffset,
			&PartitionIndex);

		IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();
		TUniquePtr<IFileHandle> FileHandle(Ipf.OpenRead(*Partition.Filename));
		if (FileHandle.IsValid() == false)
		{
			return FIoStatus(FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
				<< TEXT("Failed to open container '") << Sb.ToString() << TEXT("'"));
		}

		if (FileHandle->Seek(PartitionOffset) == false)
		{
			return FIoStatus(FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
				<< TEXT("Failed to seek to container header offset"));
		}

		FIoBuffer EncodedBlocks(EncodedSize);
		if (FileHandle->Read(EncodedBlocks.GetData(), EncodedBlocks.GetSize()) == false)
		{
			return FIoStatus(FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
				<< TEXT("Failed to read container header chunk"));
		}

		const FMemoryView EncryptionKey = EnumHasAnyFlags(Container->ContainerFlags, EIoContainerFlags::Encrypted)
			? MakeMemoryView(Container->EncryptionKey.Key, FAES::FAESKey::KeySize)
			: FMemoryView();

		FIoBuffer DecodedChunk(OffsetAndLength->GetLength());

		FIoChunkDecodingParams Params;
		Params.CompressionFormat	= CompressionMethod; 
		Params.EncryptionKey		= EncryptionKey; 
		Params.BlockSize			= uint32(Container->CompressionBlockSize);
		Params.TotalRawSize			= OffsetAndLength->GetLength();
		Params.EncodedBlockSize		= BlockSizes;
		Params.EncryptionMethod		= Container->EncryptionMethod;

		if (EncryptionMethodNeedsStoredIVs(Container->EncryptionMethod))
		{
			Params.BlockIVs = Container->EncryptionIVs.Slice(FirstBlock, BlockSizes.Num());
		}

		if (FIoChunkEncoding::Decode(Params, EncodedBlocks.GetView(), DecodedChunk.GetMutableView()) == false)
		{
			return FIoStatus(FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
				<< TEXT("Failed to deserialize container header"));
		}

		FMemoryReaderView Ar(DecodedChunk.GetView());
		Ar << OutContainerHeader;

		if (Ar.IsError() || Ar.IsCriticalError())
		{
			return FIoStatus(FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
				<< TEXT("Failed to serialize container header"));
		}

		if (bReadSoftRefs)
		{
			if (OutContainerHeader.SoftPackageReferencesSerialInfo.Offset < 0)
			{
				return FIoStatusBuilder(EIoErrorCode::ReadError)
					<< FString::Printf(TEXT("Invalid soft package reference offset '%" INT64_FMT "'"), OutContainerHeader.SoftPackageReferencesSerialInfo.Offset);
			}

			if ((OutContainerHeader.SoftPackageReferencesSerialInfo.Offset + OutContainerHeader.SoftPackageReferencesSerialInfo.Size) > Ar.TotalSize())
			{
				return FIoStatusBuilder(EIoErrorCode::ReadError)
					<< FString::Printf(TEXT("Soft package reference offset '%" INT64_FMT "' and size '%" INT64_FMT "' will seek past the end of archive size '%" INT64_FMT "'"),
						OutContainerHeader.SoftPackageReferencesSerialInfo.Offset,
						OutContainerHeader.SoftPackageReferencesSerialInfo.Size,
						Ar.TotalSize());
			}

			Ar.Seek(OutContainerHeader.SoftPackageReferencesSerialInfo.Offset);
			OutContainerHeader.SerializeSoftPackageReferences(Ar);
		}
	}

	return Container;
}

FContainerPartition& FContainer::GetPartition(uint64 Offset, uint64& OutPartitionOffset, int32* OutIndex)
{
	const int32 PartitionIndex	= IntCastChecked<int32>(Offset / PartitionSize);
	OutPartitionOffset			= Offset % PartitionSize;

	if (OutIndex != nullptr)
	{
		*OutIndex = PartitionIndex;
	}

	ensure(PartitionIndex < Partitions.Num());
	return Partitions[PartitionIndex];
}

uint64 FContainer::GetAllocatedSize() const
{
	return TocStorage.GetAllocatedSize() + ChunkLookup.DefaultMap.GetAllocatedSize() + ChunkLookup.PerfectMap.DeletedSlots.GetAllocatedSize();
}

////////////////////////////////////////////////////////////////////////////////
struct FChunkInfo
{
				FChunkInfo() = default;
				FChunkInfo(FContainer* Container, const FIoOffsetAndLength* OffsetLength);
	bool		IsValid() const { return Container != nullptr; }
	uint64		Offset() const { return OffsetLength->GetOffset(); }
	uint64		Size() const { return OffsetLength->GetLength(); }
	const FIoOffsetAndLength& GetOffsetAndLength() const { return *OffsetLength; }
	FContainer& GetContainer() { return *Container; }

private:
	FContainer*					Container = nullptr;
	const FIoOffsetAndLength*	OffsetLength = nullptr;
};

////////////////////////////////////////////////////////////////////////////////
FChunkInfo::FChunkInfo(FContainer* InContainer, const FIoOffsetAndLength* InOffsetLength)
	: Container(InContainer)
	, OffsetLength(InOffsetLength)
{
}

////////////////////////////////////////////////////////////////////////////////
class FContainersToUnload
{
public:
			FContainersToUnload() = default;
			~FContainersToUnload();
	void	Add(FUniqueContainer&& Container);
	void	TryUnload(bool bForce = false);

private:
	TArray<FUniqueContainer>	Containers;
	FMutex						Mutex;
	std::atomic<bool>			bPendingUnload{false};
};

////////////////////////////////////////////////////////////////////////////////
FContainersToUnload::~FContainersToUnload()
{
	const bool bForce = true;
	TryUnload(bForce);
}

void FContainersToUnload::Add(FUniqueContainer&& Container)
{
	TUniqueLock Lock(Mutex);
	Containers.Add(MoveTemp(Container));
	bPendingUnload.store(true, std::memory_order_relaxed);
}

void FContainersToUnload::TryUnload(bool bForce)
{
	if (bForce == false && bPendingUnload.load(std::memory_order_relaxed) == false)
	{
		return;
	}

	TArray<FUniqueContainer> ToUnload;
	{
		TDynamicUniqueLock Lock = bForce ? TDynamicUniqueLock(Mutex) : TDynamicUniqueLock(Mutex, UE::FDeferLock());
		if (bForce == false && Lock.TryLock() == false)
		{
			return;
		}
		check(Lock.OwnsLock());

		if (Containers.IsEmpty())
		{
			bPendingUnload.store(false, std::memory_order_relaxed);
			return;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(UnloadContainers);
		const double StartTimeSeconds	= FPlatformTime::Seconds();
		const double MaxWaitTimeSeconds	= FMath::Clamp(double(Config::FileIoStoreUnmountTimeOutSeconds), 1.0, 20.0);
		for (;;)
		{
			for (auto It = Containers.CreateIterator(); It; ++It)
			{
				FUniqueContainer& Container = *It;
				if (Container->ActiveReadCount.load(std::memory_order_seq_cst) > 0)
				{
					if (Container->bUnloading == false)
					{
						Container->bUnloading = true;
						for (FContainerPartition& Part : Container->Partitions)
						{
							UE_LOGF(LogIoStore, Log, "Cancelling inflight read requests for file '%ls'", *Part.Filename);
							UE::FPlatformIoDispatcher::Get().CancelAllRequests((Part.FileHandle));
						}
					}
				}
				else
				{
					ToUnload.Add(MoveTemp(Container));
					It.RemoveCurrent();
				}
			}

			if (bForce == false || Containers.IsEmpty())
			{
				break;
			}

			FPlatformProcess::SleepNoStats(0.001f);

			const double WaitTimeSeconds = FPlatformTime::Seconds() - StartTimeSeconds;
			if (WaitTimeSeconds > MaxWaitTimeSeconds)
			{
				UE_LOGF(LogIoStore, Warning, "Stopped waiting for read request(s) after %.2lf seconds", WaitTimeSeconds);
				for (FUniqueContainer& Container : Containers)
				{
					ToUnload.Add(MoveTemp(Container));
				}
				Containers.Empty();
				break;
			}
		}

		bPendingUnload.store(Containers.IsEmpty() == false, std::memory_order_relaxed);
	}

	for (FUniqueContainer& Container : ToUnload)
	{
		for (FContainerPartition& Part : Container->Partitions)
		{
			if (FIoStatus Status = UE::FPlatformIoDispatcher::Get().CloseFile(Part.FileHandle); Status.IsOk() == false)
			{
				UE_LOGF(LogIoStore, Error, "Failed to close container partition '%ls', reason '%ls'",
					*Part.Filename, *Status.ToString());
			}
		}
		UE_LOGF(LogIoStore, Log, "Unloaded container '%ls.utoc'", *Container->BaseFilePath);
	}
}

////////////////////////////////////////////////////////////////////////////////
class FFileIoStore
{
public:
	FChunkInfo						GetChunkInfo(const FIoChunkId& ChunkId) const;
	TIoStatusOr<FIoContainerHeader>	Mount(const TCHAR* TocPath, int32 MountOrder, ETocMountOptions Options);
	bool							Unmount(const TCHAR* TocPath);
	void							ReopenAllFileHandles();
	FRWLock&						GetLock() { return RwLock; }
	FRWLock&						GetLock() const { return RwLock; }
	void							Tick();
#if !UE_BUILD_SHIPPING
	void							GetChunkIds(TArray<FIoChunkId>& Out) const;
#endif
#if UE_WITH_IODISPATCHER_DEBUG_INFO
	/** Caller must hold GetLock(). */
	void							GatherMountInfo(UE::IoDispatcherDebug::FMountInfoBuilder& Builder) const;
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

private:
	TArray<FUniqueContainer>		MountedContainers;
	FContainersToUnload				ContainersToUnload;
	mutable FRWLock					RwLock;
	std::atomic_uint32_t			ContainerInstanceId{1};
};

FChunkInfo FFileIoStore::GetChunkInfo(const FIoChunkId& ChunkId) const
{
	for (const FUniqueContainer& Container : MountedContainers)
	{
		EIoStoreTocPatchFlags PatchFlags;
		if (const FIoOffsetAndLength* OffsetLength = Container->ChunkLookup.Find(ChunkId, PatchFlags))
		{
			return FChunkInfo(Container.Get(), OffsetLength);
		}

		if (EnumHasAnyFlags(PatchFlags, EIoStoreTocPatchFlags::Deleted))
		{
			// Don't iterate through lower priority containers if this entry is marked as deleted in a patch
			break;
		}
	}

	return FChunkInfo();
}

////////////////////////////////////////////////////////////////////////////////
TIoStatusOr<FIoContainerHeader>	FFileIoStore::Mount(const TCHAR* TocPath, int32 MountOrder, ETocMountOptions Options)
{
	const uint32		InstanceId = ContainerInstanceId.fetch_add(1, std::memory_order_relaxed);
	FIoContainerHeader	Hdr;

	const bool bReadSoftRefs = EnumHasAnyFlags(Options, ETocMountOptions::WithSoftReferences);
	const bool bFilesOnly = EnumHasAnyFlags(Options, ETocMountOptions::FilesOnly);
	TIoStatusOr<FUniqueContainer> Status = FContainer::Open(TocPath, MountOrder, InstanceId, bReadSoftRefs, bFilesOnly, Hdr);
	if (Status.IsOk() == false)
	{
		return Status.Status();
	}

	FUniqueContainer Container				= Status.ConsumeValueOrDie();
	const EIoContainerFlags ContainerFlags	= Container->ContainerFlags;
	int32 MountIndex						= INDEX_NONE;

	{
		FWriteScopeLock _(RwLock);

		MountIndex = Algo::UpperBound(
			MountedContainers,
			Container,
			[](const FUniqueContainer& A, const FUniqueContainer& B)
			{
				if (A->MountOrder != B->MountOrder)
				{
					return A->MountOrder > B->MountOrder;
				}
				return A->InstanceId > B->InstanceId;
			});

		MountedContainers.Insert(MoveTemp(Container), MountIndex);
	}

	UE_LOGF(LogIoStore, Display, "Mounted container '%ls', Id='%ls', Order=%d, Slot=%d, Options=(%ls), Flags=(%ls), HasSoftRefs=%ls",
		TocPath, *LexToString(Hdr.ContainerId), MountOrder, MountIndex, LexToString(Options), *LexToString(ContainerFlags),
		Hdr.SoftPackageReferences.bContainsSoftPackageReferences ? TEXT("True") : TEXT("False"));

	return Hdr;
}

bool FFileIoStore::Unmount(const TCHAR* TocPath)
{
	const FString BaseFilePath = FString(FPathViews::GetBaseFilenameWithPath(TocPath));
	
	FUniqueContainer ContainerToRemove;
	{
		FWriteScopeLock _(RwLock);

		int32 ContainerIdx = INDEX_NONE;
		for (int32 Idx = 0; FUniqueContainer& Container : MountedContainers)
		{
			if (Container->BaseFilePath == BaseFilePath)
			{
				ContainerIdx = Idx;
				break;
			}
			++Idx;
		}

		if (ContainerIdx != INDEX_NONE)
		{
			ContainerToRemove = MoveTemp(MountedContainers[ContainerIdx]);
			MountedContainers.RemoveAt(ContainerIdx);
		}
	}

	if (ContainerToRemove.IsValid() == false)
	{
		UE_LOGF(LogIoStore, Warning, "Failed to unmount container '%ls', reason 'Not Found'", TocPath);
		return false;
	}

	UE_LOGF(LogIoStore, Log, "Unmounted container '%ls'", TocPath);
	ContainersToUnload.Add(MoveTemp(ContainerToRemove));

	return true;
}

#if UE_WITH_IODISPATCHER_DEBUG_INFO
void FFileIoStore::GatherMountInfo(UE::IoDispatcherDebug::FMountInfoBuilder& Builder) const
{
	for (const FUniqueContainer& Container : MountedContainers)
	{
		UE::IoDispatcherDebug::FMountFileRecord Record;
		Record.Path = Container->BaseFilePath + TEXT(".utoc");
		Record.Type = UE::IoDispatcherDebug::EMountFileType::IoStoreToc;
		Record.State = UE::IoDispatcherDebug::EMountState::Mounted;
		Record.Order = Container->MountOrder;
		Record.Details.Emplace(TEXT("ContainerId"), LexToString(Container->ContainerId));
		Record.Details.Emplace(TEXT("Flags"), LexToString(Container->ContainerFlags));
		Builder.AddFile(MoveTemp(Record));
	}
}
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

void FFileIoStore::ReopenAllFileHandles()
{
	FWriteScopeLock _(RwLock);
	for (FUniqueContainer& Container : MountedContainers)
	{
		UE_CLOGF(Container->ActiveReadCount.load(std::memory_order_seq_cst) > 0, LogIoStore, Warning, "Calling ReopenAllFileHandles with read requests in flight");
		for (FContainerPartition& Part : Container->Partitions)
		{
			UE_LOGF(LogIoStore, Log, "Reopening container file '%ls'", *Part.Filename);
			if (FIoStatus Status = UE::FPlatformIoDispatcher::Get().CloseFile((Part.FileHandle)); Status.IsOk() == false)
			{
				UE_LOGF(LogIoStore, Error, "Failed to close container partition '%ls', reason '%ls'",
					*Part.Filename, *Status.ToString());
			}

			EIoOpenFileReadFlags Flags = EIoOpenFileReadFlags::None;
			if (EnumHasAnyFlags(Container->ContainerFlags, EIoContainerFlags::Encrypted))
			{
				Flags |= EIoOpenFileReadFlags::Encrypted;
			}
			if (EnumHasAnyFlags(Container->ContainerFlags, EIoContainerFlags::Signed))
			{
				Flags |= EIoOpenFileReadFlags::Signed;
			}

			const FIoOpenFileReadParams Params
			{
				.CompressionMethods		= Container->CompressionMethods,
				.Flags					= Flags
			};

			TIoStatusOr<FIoFileHandle> Handle = FPlatformIoDispatcher::Get().OpenFileRead(*Part.Filename, Params);
			Part.FileHandle = Handle.ConsumeValueOrDie();
		}
	}
}

void FFileIoStore::Tick()
{
	ContainersToUnload.TryUnload();
}

#if !UE_BUILD_SHIPPING
void FFileIoStore::GetChunkIds(TArray<FIoChunkId>& Out) const
{
	for (const FUniqueContainer& Container : MountedContainers)
	{
		Container->ChunkLookup.GetChunkIds(Out);
	}
}
#endif

////////////////////////////////////////////////////////////////////////////////
struct FResolvedRequest
{
	explicit FResolvedRequest(FIoRequestImpl& InDispatcherRequest)
		: DispatcherRequest(InDispatcherRequest)
	{
		check(DispatcherRequest.BackendData == nullptr);
		DispatcherRequest.BackendData = this;
	}

	static FResolvedRequest& Get(FIoRequestImpl& DispatcherRequest)
	{
		return *reinterpret_cast<FResolvedRequest*>(DispatcherRequest.BackendData);
	}

	static FResolvedRequest* TryGet(FIoRequestImpl* DispatcherRequest)
	{
		if (DispatcherRequest != nullptr && DispatcherRequest->BackendData != nullptr)
		{
			return reinterpret_cast<FResolvedRequest*>(DispatcherRequest->BackendData);
		}
		return nullptr;
	}

	FIoRequestImpl&		DispatcherRequest;
	FIoBuffer			Buffer;
	FChunkInfo			ChunkInfo;
	FIoFileReadRequest	PlatformRequest;
	FIoFileHandle		FileHandle;
	uint64				Offset = MAX_uint64;
	uint64				Size = MAX_uint64;
};

using FRequestAllocator = TSingleThreadedSlabAllocator<FResolvedRequest>;

////////////////////////////////////////////////////////////////////////////////
class FFileIoDispatcherBackend final
	: public IFileIoDispatcherBackend
#if UE_WITH_IODISPATCHER_DEBUG_INFO
	, public FIoStoreDebugInfoProvider
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
{
	using FSharedBackendContext				= TSharedPtr<const FIoDispatcherBackendContext>;
public:
											FFileIoDispatcherBackend();
	virtual									~FFileIoDispatcherBackend();

	// IFileIoDispatcherBackend
	virtual TIoStatusOr<FIoContainerHeader> Mount(
		const TCHAR* TocPath, 
		int32 Order, 
		const FGuid& EncryptionKeyGuid, 
		const FAES::FAESKey& EncryptionKey, 
		ETocMountOptions Options) override;
	virtual bool							Unmount(const TCHAR* TocPath) override;
	virtual void							ReopenAllFileHandles() override;
	virtual TIoStatusOr<FUniqueIoChunkReader> OpenChunkRead(const FIoChunkId& ChunkId) override;
	virtual bool							GetPhysicalChunkLocation(const FIoChunkId& ChunkId, FIoPhysicalFileLocation& OutLocation) override;
	virtual bool							IsInitialized() const override { return BackendContext.IsValid(); }

	// IIoDispatcherBackend
	virtual void							Initialize(TSharedRef<const FIoDispatcherBackendContext> Context) override;
	virtual void							Shutdown() override;
	virtual void							ResolveIoRequests(FIoRequestList Requests, FIoRequestList& OutUnresolved) override;
	virtual FIoRequestImpl* 				GetCompletedIoRequests() override;
	virtual void							CancelIoRequest(FIoRequestImpl* Request) override;
	virtual void							UpdatePriorityForIoRequest(FIoRequestImpl* Request) override;
	virtual bool							DoesChunkExist(const FIoChunkId& ChunkId) const override;
	virtual TIoStatusOr<uint64>				GetSizeForChunk(const FIoChunkId& ChunkId) const override;
	virtual TIoStatusOr<FIoMappedRegion>	OpenMapped(const FIoChunkId& ChunkId, const FIoReadOptions& Options) override;
	virtual const TCHAR*					GetName() const override { return TEXT("File"); }

#if UE_WITH_IODISPATCHER_DEBUG_INFO
	// UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider
	virtual void							GatherMountInfo(UE::IoDispatcherDebug::FMountInfoBuilder& Builder) const override;
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

private:
	void									HandleSignatureError(FIoRequestImpl& DispatcherRequest, uint32 FailedBlockIndex);
	FIoChunkReaderParams					MakeChunkReaderParams(FContainer& Container);

	FSharedBackendContext		BackendContext;
	FFileIoStore				IoStore;
	FRequestAllocator			RequestAllocator;
	FIoRequestList				CompletedDispatcherRequests;
	UE::FMutex					Mutex;
};

////////////////////////////////////////////////////////////////////////////////
FFileIoDispatcherBackend::FFileIoDispatcherBackend()
{
#if !UE_BUILD_SHIPPING
	IIoDebugCommands::Get().RegisterIoStore(GetName(), [this](TArray<FIoChunkId>& Out)
	{
		FReadScopeLock ReadScope(IoStore.GetLock());
		IoStore.GetChunkIds(Out);
	});
#endif //!UE_BUILD_SHIPPING

#if UE_WITH_IODISPATCHER_DEBUG_INFO
	RegisterDebugInfoProvider();
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
}

FFileIoDispatcherBackend::~FFileIoDispatcherBackend()
{
#if UE_WITH_IODISPATCHER_DEBUG_INFO
	UnregisterDebugInfoProvider();
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

#if !UE_BUILD_SHIPPING
	IIoDebugCommands::Get().UnregisterIoStore(GetName());
#endif //!UE_BUILD_SHIPPING
}

#if UE_WITH_IODISPATCHER_DEBUG_INFO
void FFileIoDispatcherBackend::GatherMountInfo(UE::IoDispatcherDebug::FMountInfoBuilder& Builder) const
{
	Builder.AddProperty(TEXT("Backend"), TEXT("FileIoDispatcherBackend"));

	FReadScopeLock ReadScope(IoStore.GetLock());
	IoStore.GatherMountInfo(Builder);
}
#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

TIoStatusOr<FIoContainerHeader> FFileIoDispatcherBackend::Mount(
	const TCHAR* TocPath, 
	int32 Order, 
	const FGuid& EncryptionKeyGuid, 
	const FAES::FAESKey& EncryptionKey, 
	ETocMountOptions Options)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/FileIoStore"));
	return IoStore.Mount(TocPath, Order, Options);
}

bool FFileIoDispatcherBackend::Unmount(const TCHAR* TocPath)
{
	if (IoStore.Unmount(TocPath))
	{
		BackendContext->WakeUpDispatcherThreadDelegate.Execute();
		return true;
	}
	return false;
}

void FFileIoDispatcherBackend::ReopenAllFileHandles()
{
	IoStore.ReopenAllFileHandles();
}

TIoStatusOr<FUniqueIoChunkReader> FFileIoDispatcherBackend::OpenChunkRead(const FIoChunkId& ChunkId)
{
	FReadScopeLock ReadScope(IoStore.GetLock());

	FChunkInfo ChunkInfo = IoStore.GetChunkInfo(ChunkId);
	if (ChunkInfo.IsValid() == false)
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}

	return MakeIoChunkReader(MakeChunkReaderParams(ChunkInfo.GetContainer()), ChunkInfo.GetOffsetAndLength());
}

bool FFileIoDispatcherBackend::GetPhysicalChunkLocation(const FIoChunkId& ChunkId, FIoPhysicalFileLocation& OutLocation)
{
	FReadScopeLock ReadScope(IoStore.GetLock());

	FChunkInfo ChunkInfo = IoStore.GetChunkInfo(ChunkId);
	if (ChunkInfo.IsValid() == false)
	{
		return false;
	}

	return GetPhysicalIoChunkLocation(MakeChunkReaderParams(ChunkInfo.GetContainer()), ChunkInfo.GetOffsetAndLength(), OutLocation);
}

FIoChunkReaderParams FFileIoDispatcherBackend::MakeChunkReaderParams(FContainer& Container)
{
	FIoChunkReaderParams Params;
	Params.CompressionBlocks	= Container.CompressionBlocks;
	Params.CompressionMethods	= Container.CompressionMethods;
	Params.EncryptionIVs		= Container.EncryptionIVs;
	Params.EncryptionMethod		= Container.EncryptionMethod;
	Params.CompressionBlockSize	= Container.CompressionBlockSize;
	Params.EncryptionKey		= EnumHasAnyFlags(Container.ContainerFlags, EIoContainerFlags::Encrypted)
		? MakeMemoryView(Container.EncryptionKey.Key, FAES::FAESKey::KeySize)
		: FMemoryView();
	Params.GetPartitionFile		= [&Container](uint64 TocOffset, FString& OutFilename, uint64& OutFileOffset)
	{
		OutFilename = Container.GetPartition(TocOffset, OutFileOffset).Filename;
		return true;
	};

	if (EnumHasAnyFlags(Container.ContainerFlags, EIoContainerFlags::Signed))
	{
		Params.BlockSignatures	= Container.CompressionBlockHashes;
		Params.bSigned			= true;
		Params.ContainerName	= Container.BaseFilePath;
	}

	return Params;
}

void FFileIoDispatcherBackend::Initialize(TSharedRef<const FIoDispatcherBackendContext> Context)
{
	BackendContext = Context;
}

void FFileIoDispatcherBackend::Shutdown()
{
}

void FFileIoDispatcherBackend::ResolveIoRequests(FIoRequestList Requests, FIoRequestList& OutUnresolved)
{
	FIoRequestList ResolvedRequests;
	{
		FReadScopeLock ReadScope(IoStore.GetLock());

		while (FIoRequestImpl* DispatcherRequest = Requests.PopHead())
		{
			const FChunkInfo ChunkInfo = IoStore.GetChunkInfo(DispatcherRequest->ChunkId);
			if (ChunkInfo.IsValid() == false)
			{
				OutUnresolved.AddTail(DispatcherRequest);
				continue;
			}

			const int64 ResolvedSize = FMath::Min(DispatcherRequest->Options.GetSize(), ChunkInfo.Size() - DispatcherRequest->Options.GetOffset());
			if (ResolvedSize > 0)
			{
				FResolvedRequest* ResolvedRequest	= RequestAllocator.Construct(*DispatcherRequest);
				ResolvedRequest->ChunkInfo			= ChunkInfo;
				ResolvedRequest->Offset				= ChunkInfo.Offset() + DispatcherRequest->Options.GetOffset();
				ResolvedRequest->Size				= ResolvedSize; 
				check(DispatcherRequest->BackendData != nullptr);

				ResolvedRequests.AddTail(DispatcherRequest);

				if (DispatcherRequest->Options.GetTargetVa() != nullptr)
				{
					DispatcherRequest->CreateBuffer(ResolvedRequest->Size);
				}
			}
			else
			{
				if (ResolvedSize < 0)
				{
					DispatcherRequest->SetFailed();
				}
				else
				{
					DispatcherRequest->CreateBuffer(0);
				}
				TUniqueLock Lock(Mutex);
				CompletedDispatcherRequests.AddTail(DispatcherRequest);
			}
		}
	}

	while (FIoRequestImpl* DispatcherRequest = ResolvedRequests.PopHead())
	{
		FResolvedRequest& ResolvedRequest = FResolvedRequest::Get(*DispatcherRequest);

		FIoBuffer& Dst						= DispatcherRequest->HasBuffer() ? DispatcherRequest->GetBuffer() : ResolvedRequest.Buffer;
		FContainer& Container				= ResolvedRequest.ChunkInfo.GetContainer();
		const int32 FirstCompressedBlock	= IntCastChecked<int32>(ResolvedRequest.Offset / Container.CompressionBlockSize);
		const int32 LastCompressedBlock		= IntCastChecked<int32>((ResolvedRequest.Offset + ResolvedRequest.Size - 1) / Container.CompressionBlockSize);
		uint64 RequestStartOffsetInBlock	= ResolvedRequest.Offset - (FirstCompressedBlock * Container.CompressionBlockSize);

		// All encoded blocks for a chunk always resides in the same .ucas file 
		const FIoStoreTocCompressedBlockEntry& FirstBlock	= Container.CompressionBlocks[FirstCompressedBlock];
		uint64 FirstBlockOffsetInPartition					= MAX_uint64;
		FContainerPartition& Partition						= Container.GetPartition(FirstBlock.GetOffset(), FirstBlockOffsetInPartition);
		ResolvedRequest.FileHandle							= Partition.FileHandle;

		FIoScatterGatherRequestParams ScatterGather(Partition.FileHandle, Dst, ResolvedRequest.Size, DispatcherRequest, DispatcherRequest->Priority, &DispatcherRequest->GetInheritedContext());

		// Scatter offsets
		uint64 RequestRemainingBytes	= ResolvedRequest.Size;
		uint64 OffsetInRequest			= 0;
		uint64 BlockFileOffset			= FirstBlockOffsetInPartition;		

		for (int32 BlockIndex = FirstCompressedBlock; BlockIndex <= LastCompressedBlock; ++BlockIndex)
		{
			const FIoStoreTocCompressedBlockEntry& CompressedBlock	= Container.CompressionBlocks[BlockIndex];

			const uint32 BlockCompressedSize	= CompressedBlock.GetCompressedSize();
			const uint32 BlockUncompressedSize	= CompressedBlock.GetUncompressedSize();
			const uint32 BlockFileSize			= Align(BlockCompressedSize, FAES::AESBlockSize);
			const uint64 ScatterOffset			= RequestStartOffsetInBlock;
			const uint64 ScatterSize			= FMath::Min<uint64>(CompressedBlock.GetUncompressedSize() - RequestStartOffsetInBlock, RequestRemainingBytes);
			const uint64 DstOffset				= OffsetInRequest;

			FMemoryView EncryptionKey;
			if (EnumHasAnyFlags(Container.ContainerFlags, EIoContainerFlags::Encrypted))
			{
				EncryptionKey = MakeMemoryView(Container.EncryptionKey.Key, FAES::FAESKey::KeySize);
			}

			FName CompressionMethod = NAME_None;
			if (EnumHasAnyFlags(Container.ContainerFlags, EIoContainerFlags::Compressed))
			{
				CompressionMethod = Container.CompressionMethods[CompressedBlock.GetCompressionMethodIndex()];
			}

			FMemoryView BlockHash;
			if (EnumHasAnyFlags(Container.ContainerFlags, EIoContainerFlags::Signed))
			{
				const FSHAHash& ShaHash = Container.CompressionBlockHashes[BlockIndex];
				BlockHash				= MakeMemoryView(ShaHash.Hash, sizeof(ShaHash.Hash));
			}

			// Defaults to AES-ECB
			FIoBlockCipherParams Cipher;

			if (EncryptionMethodNeedsStoredIVs(Container.EncryptionMethod))
			{
				Cipher.Method	= Container.EncryptionMethod;
				Cipher.IV		= &Container.EncryptionIVs[BlockIndex];
			}

			ScatterGather.Scatter(
				BlockFileOffset, 
				BlockIndex,
				BlockCompressedSize,
				BlockUncompressedSize,
				ScatterOffset,
				ScatterSize,
				DstOffset,
				CompressionMethod,
				EncryptionKey,
				BlockHash,
				Cipher,
				EIoSignatureHashFunction::Sha1);

			BlockFileOffset				+= BlockFileSize;
			RequestRemainingBytes		-= ScatterSize; 
			OffsetInRequest				+= ScatterSize;
			RequestStartOffsetInBlock	= 0;
		}

		Container.ActiveReadCount.fetch_add(1, std::memory_order_relaxed);
		ResolvedRequest.PlatformRequest = FPlatformIoDispatcher::Get().ReadScatterGather(
			MoveTemp(ScatterGather),
			[this](FIoFileReadResult&& Result)
			{
				FIoRequestImpl* DispatcherRequest = reinterpret_cast<FIoRequestImpl*>(Result.UserData);
				if (DispatcherRequest->IsCancelled() == false && Result.ErrorCode != EIoErrorCode::Ok) 
				{
					DispatcherRequest->SetFailed();
					if (Result.ErrorCode == EIoErrorCode::SignatureError)
					{
						HandleSignatureError(*DispatcherRequest, Result.FailedBlockId);
					}
				}
				{
					UE::TUniqueLock Lock(Mutex);
					CompletedDispatcherRequests.AddTail(DispatcherRequest);
				}
				BackendContext->WakeUpDispatcherThreadDelegate.Execute();
			});

		if (ResolvedRequest.PlatformRequest.IsValid() == false)
		{
			UE_LOGF(LogIoStore, Warning, "Failed to create platform read request, ChunkId='%ls' Filenname='%ls'",
				*LexToString(ResolvedRequest.DispatcherRequest.ChunkId), *Container.BaseFilePath);
			ResolvedRequest.DispatcherRequest.SetFailed();	
			{
				UE::TUniqueLock Lock(Mutex);
				CompletedDispatcherRequests.AddTail(DispatcherRequest);
			}
		}
	}
}

FIoRequestImpl* FFileIoDispatcherBackend::GetCompletedIoRequests()
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/FileIoStore"));

	FIoRequestList LocalCompletedDispatcherRequests;
	{
		UE::TUniqueLock Lock(Mutex);
		LocalCompletedDispatcherRequests = MoveTemp(CompletedDispatcherRequests);
		CompletedDispatcherRequests = FIoRequestList();
	}

	TArray<FIoFileReadRequest, TInlineAllocator<64>> PlatformRequestsToDelete;
	for (FIoRequestImpl& DispatcherRequest : LocalCompletedDispatcherRequests)
	{
		FResolvedRequest& ResolvedRequest = FResolvedRequest::Get(DispatcherRequest);
		PlatformRequestsToDelete.Add(ResolvedRequest.PlatformRequest);
		check(ResolvedRequest.ChunkInfo.GetContainer().ActiveReadCount > 0);
		ResolvedRequest.ChunkInfo.GetContainer().ActiveReadCount.fetch_sub(1, std::memory_order_relaxed);

		const bool bSucceeded = !DispatcherRequest.IsFailed() && !DispatcherRequest.IsCancelled();
		check(!bSucceeded || ResolvedRequest.Buffer.GetSize() > 0 || DispatcherRequest.GetBuffer().GetSize() > 0);
		if (bSucceeded)
		{
			if (DispatcherRequest.HasBuffer() == false)
			{
				DispatcherRequest.SetResult(MoveTemp(ResolvedRequest.Buffer));
			}
		}

		RequestAllocator.Destroy(&ResolvedRequest);
		DispatcherRequest.BackendData = nullptr;
	}
	FPlatformIoDispatcher::Get().DeleteRequests(PlatformRequestsToDelete);

	IoStore.Tick();

	return LocalCompletedDispatcherRequests.GetHead();
}

void FFileIoDispatcherBackend::CancelIoRequest(FIoRequestImpl* DispatcherRequest)
{
	if (FResolvedRequest* ResolvedRequest = FResolvedRequest::TryGet(DispatcherRequest))
	{
		FPlatformIoDispatcher::Get().CancelRequest(ResolvedRequest->PlatformRequest);
	}
}

void FFileIoDispatcherBackend::UpdatePriorityForIoRequest(FIoRequestImpl* DispatcherRequest)
{
	if (FResolvedRequest* ResolvedRequest = FResolvedRequest::TryGet(DispatcherRequest))
	{
		FPlatformIoDispatcher::Get().UpdatePriority(ResolvedRequest->PlatformRequest, DispatcherRequest->Priority);
	}
}

bool FFileIoDispatcherBackend::DoesChunkExist(const FIoChunkId& ChunkId) const
{
	FReadScopeLock ReadScope(IoStore.GetLock());

	const FChunkInfo ChunkInfo = IoStore.GetChunkInfo(ChunkId);
	return ChunkInfo.IsValid();
}

TIoStatusOr<uint64> FFileIoDispatcherBackend::GetSizeForChunk(const FIoChunkId& ChunkId) const
{
	FReadScopeLock ReadScope(IoStore.GetLock());

	if (const FChunkInfo ChunkInfo = IoStore.GetChunkInfo(ChunkId); ChunkInfo.IsValid())
	{
		return ChunkInfo.Size();
	}

	return FIoStatus::Unknown;
}

TIoStatusOr<FIoMappedRegion> FFileIoDispatcherBackend::OpenMapped(const FIoChunkId& ChunkId, const FIoReadOptions& Options)
{
	if (!FPlatformProperties::SupportsMemoryMappedFiles())
	{
		return FIoStatus(EIoErrorCode::Unknown, TEXT("Platform does not support memory mapped files"));
	}

	if (Options.GetTargetVa() != nullptr)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Invalid read options"));
	}

	FReadScopeLock ReadScope(IoStore.GetLock());
	FChunkInfo ChunkInfo = IoStore.GetChunkInfo(ChunkId);
	if (ChunkInfo.IsValid() == false)
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}

	const int64 ResolvedOffset	= ChunkInfo.Offset();
	const int64 ResolvedSize	= FMath::Min(Options.GetSize(), ChunkInfo.Size() - Options.GetOffset());
	FContainer& Container		= ChunkInfo.GetContainer();
	const int32 BlockIndex		= IntCastChecked<int32>(ResolvedOffset / Container.CompressionBlockSize);

	const FIoStoreTocCompressedBlockEntry& Block	= Container.CompressionBlocks[BlockIndex];
	uint64 BlockOffsetInPartition					= MAX_uint64;
	FContainerPartition& Partition					= Container.GetPartition(Block.GetOffset(), BlockOffsetInPartition);

	if (EnumHasAnyFlags(Container.ContainerFlags, EIoContainerFlags::Encrypted))
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Encrypted chunks cannot be memory mapped"));
	}

	TSharedPtr<IMappedFileHandle> MappedFileHandle = GetOrCreateMappedFileHandle(Partition);
	if (MappedFileHandle.IsValid() == false)
	{
		return FIoStatus(EIoErrorCode::FileOpenFailed);
	}

	// Map through the proxy so the returned region holds a reference to the shared handle.
	TUniquePtr<IMappedFileHandle> MappedFileHandleProxy = MakeUnique<FMappedFileProxy>(
		MappedFileHandle,
		MappedFileHandle->GetFileSize(),
		IntCastChecked<int64>(BlockOffsetInPartition));

	if (IMappedFileRegion* MappedFileRegion = MappedFileHandleProxy->MapRegion(IntCastChecked<int64>(Options.GetOffset()), ResolvedSize))
	{
		return FIoMappedRegion
		{
			.MappedFileHandle	= MappedFileHandleProxy.Release(),
			.MappedFileRegion	= MappedFileRegion
		};
	}
	else
	{
		UE_LOGF(LogIoStore, Error, "Failed to memory map region, ChunkId='%ls', Filename='%ls', Region=(%llu, %lld)",
			*LexToString(ChunkId), *Partition.Filename, BlockOffsetInPartition + Options.GetOffset(), ResolvedSize);
	}

	return FIoStatus(EIoErrorCode::ReadError);
}

void FFileIoDispatcherBackend::HandleSignatureError(FIoRequestImpl& DispatcherRequest, uint32 FailedBlockIndex)
{
	FIoSignatureError SignatureError;
	{
		FWriteScopeLock _(IoStore.GetLock());

		FResolvedRequest& ResolvedRequest				= FResolvedRequest::Get(DispatcherRequest);
		const FContainer& Container						= ResolvedRequest.ChunkInfo.GetContainer();
		const FIoStoreTocCompressedBlockEntry& Block	= Container.CompressionBlocks[FailedBlockIndex];

		int32 PartIdx = 0; 
		for (const FContainerPartition& Part : Container.Partitions)
		{
			if (Part.FileHandle.Value() == ResolvedRequest.FileHandle.Value())
			{
				break;
			}
			PartIdx++;
		}

		UE_LOGF(LogIoStore, Warning, "Signature error detected, ChunkId='%ls', Filename='%ls', Offset=%llu",
				*LexToString(DispatcherRequest.ChunkId), *Container.Partitions[PartIdx].Filename, Block.GetOffset());

		SignatureError.ContainerName	= Container.BaseFilePath; 
		SignatureError.BlockIndex		= FailedBlockIndex; 
		SignatureError.ExpectedHash		= Container.CompressionBlockHashes[FailedBlockIndex];
		//SignatureError.ActualHash		= Is this really needed?
	}

	check(BackendContext);
	if (BackendContext->SignatureErrorDelegate.IsBound())
	{
		BackendContext->SignatureErrorDelegate.Broadcast(SignatureError);
	}
}

////////////////////////////////////////////////////////////////////////////////
TSharedPtr<IFileIoDispatcherBackend> MakeFileIoDispatcherBackend()
{
	return MakeShared<FFileIoDispatcherBackend>();
}

////////////////////////////////////////////////////////////////////////////////
class FIoChunkReader final
	: public IIoChunkReader
{
public:
	FIoChunkReader(
		const FIoChunkReaderParams& Params,
		int32 InFirstBlockIndex,
		int32 NumBlocks,
		uint64 InChunkOffset,
		uint64 InChunkSize,
		FString&& InFilename,
		uint64 InFileOffset,
		TUniquePtr<IFileHandle>&& InFileHandle);

	virtual uint64		GetSize() const override;
	virtual FIoStatus	Read(uint64 Offset, FMutableMemoryView Dst, FIoSignatureError* OutSignatureError) override;

private:
	TArray<FIoStoreTocCompressedBlockEntry>	CompressionBlocks;
	TArray<FName>							CompressionMethods;
	TArray<FIoStoreEncryptionIV>			EncryptionIVs;
	TArray<FSHAHash>						BlockSignatures;
	FAES::FAESKey							EncryptionKey;
	EIoEncryptionMethod						EncryptionMethod;
	uint64									CompressionBlockSize;
	uint64									ChunkOffset;
	uint64									ChunkSize;
	int32									FirstBlockIndex;
	bool									bEncrypted;
	bool									bSigned;
	FString									ContainerName;
	FString									Filename;
	uint64									FileOffset;
	TUniquePtr<IFileHandle>					FileHandle;
	UE::FMutex								FileHandleMutex;
};

////////////////////////////////////////////////////////////////////////////////
FIoChunkReader::FIoChunkReader(
	const FIoChunkReaderParams& Params,
	int32 InFirstBlockIndex,
	int32 NumBlocks,
	uint64 InChunkOffset,
	uint64 InChunkSize,
	FString&& InFilename,
	uint64 InFileOffset,
	TUniquePtr<IFileHandle>&& InFileHandle)
		: CompressionBlocks(Params.CompressionBlocks.Slice(InFirstBlockIndex, NumBlocks))
		, CompressionMethods(Params.CompressionMethods)
		, EncryptionMethod(Params.EncryptionMethod)
		, CompressionBlockSize(Params.CompressionBlockSize)
		, ChunkOffset(InChunkOffset)
		, ChunkSize(InChunkSize)
		, FirstBlockIndex(InFirstBlockIndex)
		, bEncrypted(Params.EncryptionKey.GetSize() == FAES::FAESKey::KeySize)
		, bSigned(Params.bSigned)
		, ContainerName(Params.ContainerName)
		, Filename(MoveTemp(InFilename))
		, FileOffset(InFileOffset)
		, FileHandle(MoveTemp(InFileHandle))
{
	if (bEncrypted)
	{
		FMemory::Memcpy(EncryptionKey.Key, Params.EncryptionKey.GetData(), FAES::FAESKey::KeySize);

		if (EncryptionMethodNeedsStoredIVs(EncryptionMethod))
		{
			EncryptionIVs = Params.EncryptionIVs.Slice(InFirstBlockIndex, NumBlocks);
		}
	}

	if (bSigned && InFirstBlockIndex < Params.BlockSignatures.Num())
	{
		BlockSignatures = Params.BlockSignatures.Slice(InFirstBlockIndex, FMath::Min(NumBlocks, Params.BlockSignatures.Num() - InFirstBlockIndex));
	}
}

uint64 FIoChunkReader::GetSize() const
{
	return ChunkSize;
}

FIoStatus FIoChunkReader::Read(uint64 Offset, FMutableMemoryView Dst, FIoSignatureError* OutSignatureError)
{
	LLM_SCOPE_BYNAME(TEXT("Filesystem/IODispatcher"));
	TRACE_CPUPROFILER_EVENT_SCOPE(FIoChunkReader::Read);

	if (Offset > ChunkSize || Dst.GetSize() > ChunkSize - Offset)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Read range is outside of the chunk"));
	}

	if (Dst.IsEmpty())
	{
		return FIoStatus::Ok;
	}

	const uint64 BlockSize	= CompressionBlockSize;
	const uint64 RangeStart	= ChunkOffset + Offset;
	const uint64 RangeEnd	= RangeStart + Dst.GetSize();
	const int32 FirstBlock	= IntCastChecked<int32>(RangeStart / BlockSize) - FirstBlockIndex;
	const int32 LastBlock	= IntCastChecked<int32>((RangeEnd - 1) / BlockSize) - FirstBlockIndex;

	if (FirstBlock < 0 || LastBlock >= CompressionBlocks.Num())
	{
		return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Compression block index out of range"));
	}

	const FIoStoreTocCompressedBlockEntry& FirstEntry	= CompressionBlocks[FirstBlock];
	const FIoStoreTocCompressedBlockEntry& LastEntry	= CompressionBlocks[LastBlock];
	const uint64 EncodedSize							= LastEntry.GetOffset() + Align(LastEntry.GetCompressedSize(), FAES::AESBlockSize) - FirstEntry.GetOffset();
	const uint64 EncodedFileOffset						= FileOffset + (FirstEntry.GetOffset() - CompressionBlocks[0].GetOffset());

	FIoBuffer EncodedBlocks(EncodedSize);
	{
		UE::TUniqueLock Lock(FileHandleMutex);
		if (FileHandle->Seek(int64(EncodedFileOffset)) == false || FileHandle->Read(EncodedBlocks.GetData(), int64(EncodedSize)) == false)
		{
			return FIoStatus(FIoStatusBuilder(EIoErrorCode::ReadError) << TEXT("Failed to read container partition '") << Filename << TEXT("'"));
		}
	}

	const FMemoryView KeyView = bEncrypted ? MakeMemoryView(EncryptionKey.Key, FAES::FAESKey::KeySize) : FMemoryView();

	uint64 RawOffset = RangeStart % BlockSize;
	for (int32 BlockIndex = FirstBlock; BlockIndex <= LastBlock; ++BlockIndex)
	{
		const FIoStoreTocCompressedBlockEntry& Entry	= CompressionBlocks[BlockIndex];
		const uint32 EncodedBlockSize					= Entry.GetCompressedSize();
		const uint64 RawBlockSize						= Entry.GetUncompressedSize();
		const uint64 RawReadSize						= FMath::Min(Dst.GetSize(), RawBlockSize - RawOffset);
		const FMemoryView EncodedBlock					= EncodedBlocks.GetView().Mid(Entry.GetOffset() - FirstEntry.GetOffset(), Align(EncodedBlockSize, FAES::AESBlockSize));
		const int32 ContainerBlockIndex					= FirstBlockIndex + BlockIndex;

		if (bSigned)
		{
			const bool bHasSignature = BlockSignatures.IsValidIndex(BlockIndex);
			FSHAHash BlockHash;
			FSHA1::HashBuffer(EncodedBlock.GetData(), EncodedBlock.GetSize(), BlockHash.Hash);
			if (!bHasSignature || BlockHash != BlockSignatures[BlockIndex])
			{
				UE_LOGF(LogIoStore, Warning, "Signature error detected in container '%ls' at block index '%d'%ls",
					*ContainerName, ContainerBlockIndex, bHasSignature ? TEXT("") : TEXT(", missing block signature"));

				if (OutSignatureError != nullptr)
				{
					OutSignatureError->ContainerName	= ContainerName;
					OutSignatureError->BlockIndex		= ContainerBlockIndex;
					OutSignatureError->ExpectedHash		= bHasSignature ? BlockSignatures[BlockIndex] : FSHAHash();
					OutSignatureError->ActualHash		= BlockHash;
				}

				return FIoStatus(EIoErrorCode::SignatureError, FString::Printf(TEXT("Signature error in block %d in '%s'"), ContainerBlockIndex, *Filename));
			}
		}

		FIoChunkDecodingParams DecodingParams;
		DecodingParams.CompressionFormat	= CompressionMethods[Entry.GetCompressionMethodIndex()];
		DecodingParams.EncryptionKey		= KeyView;
		DecodingParams.EncryptionMethod		= EncryptionMethod;
		DecodingParams.BlockSize			= uint32(BlockSize);
		DecodingParams.TotalRawSize			= RawBlockSize;
		DecodingParams.RawOffset			= RawOffset;
		DecodingParams.EncodedBlockSize		= MakeArrayView(&EncodedBlockSize, 1);

		if (bEncrypted && EncryptionMethodNeedsStoredIVs(EncryptionMethod))
		{
			DecodingParams.BlockIVs = MakeArrayView(EncryptionIVs).Slice(BlockIndex, 1);
		}

		if (FIoChunkEncoding::Decode(DecodingParams, EncodedBlock, Dst.Left(RawReadSize)) == false)
		{
			return FIoStatus(EIoErrorCode::CompressionError, FString::Printf(TEXT("Failed to decode block %d in '%s'"), ContainerBlockIndex, *Filename));
		}

		Dst += RawReadSize;
		RawOffset = 0;
	}

	check(Dst.IsEmpty());
	return FIoStatus::Ok;
}

////////////////////////////////////////////////////////////////////////////////
TIoStatusOr<FUniqueIoChunkReader> MakeIoChunkReader(const FIoChunkReaderParams& Params, const FIoOffsetAndLength& OffsetAndLength)
{
	const uint64 ChunkOffset	= OffsetAndLength.GetOffset();
	const uint64 ChunkSize		= OffsetAndLength.GetLength();

	if (ChunkSize == 0)
	{
		return FUniqueIoChunkReader(MakeUnique<FIoChunkReader>(Params, 0, 0, ChunkOffset, ChunkSize, FString(), 0, TUniquePtr<IFileHandle>()));
	}

	if (Params.CompressionBlockSize == 0)
	{
		return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Invalid compression block size"));
	}

	const uint64 BlockSize	= Params.CompressionBlockSize;
	const int32 FirstBlock	= IntCastChecked<int32>(ChunkOffset / BlockSize);
	const int32 LastBlock	= IntCastChecked<int32>((ChunkOffset + ChunkSize - 1) / BlockSize);

	if (LastBlock >= Params.CompressionBlocks.Num())
	{
		return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Compression block index out of range"));
	}

	FString Filename;
	uint64 FileOffset = 0;
	if (Params.GetPartitionFile(Params.CompressionBlocks[FirstBlock].GetOffset(), Filename, FileOffset) == false)
	{
		return FIoStatus(EIoErrorCode::NotFound, TEXT("Container partition not found"));
	}

	TUniquePtr<IFileHandle> FileHandle(IPlatformFile::GetPlatformPhysical().OpenRead(*Filename));
	if (FileHandle.IsValid() == false)
	{
		return FIoStatus(FIoStatusBuilder(EIoErrorCode::FileOpenFailed) << TEXT("Failed to open container partition '") << Filename << TEXT("'"));
	}

	return FUniqueIoChunkReader(MakeUnique<FIoChunkReader>(
		Params,
		FirstBlock,
		LastBlock - FirstBlock + 1,
		ChunkOffset,
		ChunkSize,
		MoveTemp(Filename),
		FileOffset,
		MoveTemp(FileHandle)));
}

bool GetPhysicalIoChunkLocation(const FIoChunkReaderParams& Params, const FIoOffsetAndLength& OffsetAndLength, FIoPhysicalFileLocation& OutLocation)
{
	const uint64 ChunkOffset	= OffsetAndLength.GetOffset();
	const uint64 ChunkSize		= OffsetAndLength.GetLength();

	if (ChunkSize == 0 || Params.CompressionBlockSize == 0)
	{
		return false;
	}

	const uint64 BlockSize	= Params.CompressionBlockSize;
	const int32 FirstBlock	= IntCastChecked<int32>(ChunkOffset / BlockSize);
	const int32 LastBlock	= IntCastChecked<int32>((ChunkOffset + ChunkSize - 1) / BlockSize);

	if (LastBlock >= Params.CompressionBlocks.Num())
	{
		return false;
	}

	const FIoStoreTocCompressedBlockEntry& FirstEntry = Params.CompressionBlocks[FirstBlock];
	const FIoStoreTocCompressedBlockEntry& LastEntry = Params.CompressionBlocks[LastBlock];

	FName CompressionMethod = NAME_None;
	for (int32 BlockIndex = FirstBlock; BlockIndex <= LastBlock && CompressionMethod.IsNone(); ++BlockIndex)
	{
		CompressionMethod = Params.CompressionMethods[Params.CompressionBlocks[BlockIndex].GetCompressionMethodIndex()];
	}

	const bool bEncrypted = Params.EncryptionKey.IsEmpty() == false;
	const uint64 EncodedSize = LastEntry.GetOffset() + Align(LastEntry.GetCompressedSize(), FAES::AESBlockSize) - FirstEntry.GetOffset();

	FString Filename;
	uint64 FileOffset = 0;
	if (Params.GetPartitionFile(FirstEntry.GetOffset(), Filename, FileOffset) == false)
	{
		return false;
	}

	OutLocation = FIoPhysicalFileLocation
	{
		.Filename			= MoveTemp(Filename),
		.Offset				= FileOffset,
		.Size				= CompressionMethod.IsNone() && !bEncrypted ? ChunkSize : EncodedSize,
		.CompressionMethod	= CompressionMethod,
		.bEncrypted			= bEncrypted
	};

	return true;
}

} // namespace UE::IoStore
