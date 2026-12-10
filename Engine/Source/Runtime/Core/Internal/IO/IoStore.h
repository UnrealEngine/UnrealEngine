// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/MappedFileHandle.h"
#include "Containers/Array.h"
#include "Experimental/ConcurrentLinearAllocator.h"
#include "HAL/Platform.h"
#include "HAL/UnrealMemory.h"
#include "IO/IoChunkEncoding.h"
#include "IO/IoContainerId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoEncryption.h"
#include "IO/IoOffsetLength.h"
#include "Logging/LogMacros.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Guid.h"
#include "Misc/SecureHash.h"
#include "Misc/TVariant.h"
#include "UObject/NameTypes.h"

CORE_API DECLARE_LOG_CATEGORY_EXTERN(LogIoStore, Log, All);

/**
 * I/O store container format version
 */
enum class EIoStoreTocVersion : uint8
{
	Invalid = 0,
	Initial,
	DirectoryIndex,
	PartitionSize,
	PerfectHash,
	PerfectHashWithOverflow,
	OnDemandMetaData,
	RemovedOnDemandMetaData,
	ReplaceIoChunkHashWithIoHash,
	AddedSourceHashes,
	ContainerEncryptionMethod,
	TocPatchFlags,
	EncryptedTocSections,
	LatestPlusOne,
	Latest = LatestPlusOne - 1
};

/**
 * I/O Store TOC header.
 */
struct FIoStoreTocHeader
{
	static constexpr inline char TocMagicImg[] = "-==--==--==--==-";

	uint8	TocMagic[16] = { 0 };
	uint8	Version = 0;
	uint8	Reserved0 = 0;
	uint16	Reserved1 = 0;
	uint32	TocHeaderSize = 0;
	uint32	TocEntryCount = 0;
	uint32	TocCompressedBlockEntryCount = 0;
	uint32	TocCompressedBlockEntrySize = 0;	// For sanity checking
	uint32	CompressionMethodNameCount = 0;
	uint32	CompressionMethodNameLength = 0;
	uint32	CompressionBlockSize = 0;
	uint32	DirectoryIndexSize = 0;
	uint32	PartitionCount = 0;
	FIoContainerId ContainerId;
	FGuid	EncryptionKeyGuid;
	EIoContainerFlags ContainerFlags = EIoContainerFlags::None;
	EIoEncryptionMethod EncryptionMethod = EIoEncryptionMethod::None;
	uint16	Reserved4 = 0;
	uint32	TocChunkPerfectHashSeedsCount = 0;
	uint64	PartitionSize = 0;
	uint32	TocChunksWithoutPerfectHashCount = 0;
	uint32	TocSourceHashCount = 0;
	uint32	EncryptionIVCount = 0;
	uint32	ChunkIdsSize = 0;
	uint32	ChunkMetaDataSize = 0;
	uint32	SourceHashesSize = 0;
	uint64	Reserved9[3] = { 0 };

	static constexpr uint32 EncryptedTocSectionIVCount = 2;
	static constexpr uint32 RuntimeBlockIVIdx = 0;
	static constexpr uint32 ToolingBlockIVIdx = 1;

	bool HasEncryptedTocSections() const
	{
		return Version >= static_cast<uint8>(EIoStoreTocVersion::EncryptedTocSections) && EnumHasAnyFlags(ContainerFlags, EIoContainerFlags::Encrypted)
			&& !EncryptionMethodExcludesStoredIVs(EncryptionMethod);
	}

	uint32 GetTocSectionIVCount() const
	{
		return (HasEncryptedTocSections() && EncryptionMethodNeedsStoredIVs(EncryptionMethod)) ? EncryptedTocSectionIVCount : 0;
	}

	void MakeMagic()
	{
		FMemory::Memcpy(TocMagic, TocMagicImg, sizeof TocMagic);
	}

	bool CheckMagic() const
	{
		return FMemory::Memcmp(TocMagic, TocMagicImg, sizeof TocMagic) == 0;
	}
};

static_assert(sizeof(FIoStoreTocHeader) == 144, "New EIoStoreTocVersion version needed when FIoStoreTocHeader size changes");

enum class FIoStoreTocEntryMetaFlags : uint8
{
	None,
	Compressed		= (1 << 0),
	MemoryMapped	= (1 << 1),
	/** The chunk has a source hash that differs from its IoChunkHash, held in the TOC source hash table. */
	HasSourceHash	= (1 << 2)
};

ENUM_CLASS_FLAGS(FIoStoreTocEntryMetaFlags);

enum class EIoStoreTocPatchFlags : uint8
{
	None		= 0,
	Deleted		= (1 << 0)
};
ENUM_CLASS_FLAGS(EIoStoreTocPatchFlags);

/**
 * TOC entry meta data
 */
struct FIoStoreTocEntryMeta
{
	/**
	 * Hash of the chunk payload as the container logically holds it, taken after any post cook
	 * assembly or bulk data map patching but before compression and encryption. This is neither
	 * the hash of the bytes on disk nor, for assembled chunks, the hash of the cooked source.
	 */
	FIoHash IoChunkHash;
	FIoStoreTocEntryMetaFlags Flags = FIoStoreTocEntryMetaFlags::None;
	uint8 Pad[3] = { 0 };
};

/**
 * Associates a TOC entry with a source hash that differs from its FIoStoreTocEntryMeta::IoChunkHash.
 *
 * A source hash identifies the inputs a chunk was built from rather than the payload itself, and is
 * what the reference chunk database and the compression DDC key are looked up by. Only chunks
 * assembled or patched after cooking need one, so this table is sparse and sorted by ChunkId, holding
 * an entry for exactly the chunks flagged with FIoStoreTocEntryMetaFlags::HasSourceHash.
 *
 * Keyed by chunk id rather than TOC entry index so nothing that reorders entries can invalidate it.
 * A stale index would silently resolve to another chunk's source hash, which could let data built
 * from different inputs be reused.
 */
struct FIoStoreTocSourceHashEntry
{
	FIoChunkId ChunkId;
	FIoHash SourceHash;
};

/**
 * Compression block entry.
 */
struct FIoStoreTocCompressedBlockEntry
{
	static constexpr uint32 OffsetBits = 40;
	static constexpr uint64 OffsetMask = (1ull << OffsetBits) - 1ull;
	static constexpr uint32 SizeBits = 24;
	static constexpr uint32 SizeMask = (1 << SizeBits) - 1;
	static constexpr uint32 SizeShift = 8;

	inline uint64 GetOffset() const
	{
		const uint64* Offset = reinterpret_cast<const uint64*>(Data);
		return *Offset & OffsetMask;
	}

	inline void SetOffset(uint64 InOffset)
	{
		uint64* Offset = reinterpret_cast<uint64*>(Data);
		*Offset = InOffset & OffsetMask;
	}

	inline uint32 GetCompressedSize() const
	{
		const uint32* Size = reinterpret_cast<const uint32*>(Data) + 1;
		return (*Size >> SizeShift) & SizeMask;
	}

	inline void SetCompressedSize(uint32 InSize)
	{
		uint32* Size = reinterpret_cast<uint32*>(Data) + 1;
		*Size |= (uint32(InSize) << SizeShift);
	}

	inline uint32 GetUncompressedSize() const
	{
		const uint32* UncompressedSize = reinterpret_cast<const uint32*>(Data) + 2;
		return *UncompressedSize & SizeMask;
	}

	inline void SetUncompressedSize(uint32 InSize)
	{
		uint32* UncompressedSize = reinterpret_cast<uint32*>(Data) + 2;
		*UncompressedSize = InSize & SizeMask;
	}

	inline uint8 GetCompressionMethodIndex() const
	{
		const uint32* Index = reinterpret_cast<const uint32*>(Data) + 2;
		return static_cast<uint8>(*Index >> SizeBits);
	}

	inline void SetCompressionMethodIndex(uint8 InIndex)
	{
		uint32* Index = reinterpret_cast<uint32*>(Data) + 2;
		*Index |= uint32(InIndex) << SizeBits;
	}

private:
	/* 5 bytes offset, 3 bytes for size / uncompressed size and 1 byte for compresseion method. */
	uint8 Data[5 + 3 + 3 + 1];
};

/**
 * TOC resource read options.
 */
enum class EIoStoreTocReadOptions
{
	Default,
	ReadDirectoryIndex	= (1 << 0),
	ReadTocMeta			= (1 << 1),
	ReadAll				= ReadDirectoryIndex | ReadTocMeta
};
ENUM_CLASS_FLAGS(EIoStoreTocReadOptions);


struct FIoStoreTocResourceStorage
{
	FIoStoreTocResourceStorage() = default;
	CORE_API explicit FIoStoreTocResourceStorage(const TCHAR* TocFilePath);

	bool IsLoaded() const { return !Data.IsType<FEmptyVariantState>(); }
	CORE_API uint64 GetAllocatedSize() const;

	template<typename T>
	TConstArrayView<T> ChopView(int32 Num)
	{
		const int32 RequestedSize = Num * static_cast<int32>(sizeof(T));
		TConstArrayView<uint8> Bytes = ChopBytes(RequestedSize);
		check(RequestedSize == Bytes.Num());
		return TConstArrayView<T>(reinterpret_cast<const T*>(Bytes.GetData()), Num);
	}

	template<typename T>
	TArray<T> ChopArray(int32 Num)
	{
		TArray<T> Result(ChopView<T>(Num));
		if (!Result.IsEmpty())
		{
			ReleaseOwnershipOfLastBlock();
		}
		return Result;
	}

	/** Advances the read cursor past Size bytes without mapping or reading them. False if the seek failed. */
	[[nodiscard]] CORE_API bool Skip(int32 Size);

	/** Allocates a buffer owned by this storage, valid for the lifetime of the storage (also after a move). */
	CORE_API TArrayView<uint8> AllocateOwned(int32 Size);

	CORE_API void FinalizeRead();

private:
	CORE_API void ReleaseOwnershipOfLastBlock();

	struct FIOStoreAllocationTag
	{
		static constexpr uint32 BlockSize = 64 * 1024;
		static constexpr bool AllowOversizedBlocks = true;
		static constexpr bool RequiresAccurateSize = true;
		static constexpr bool InlineBlockAllocation = false;
		static constexpr const char* TagName = "IOStoreLinear";

		using Allocator = TBlockAllocationLockFreeCache<BlockSize, FAlignedAllocator>;
	};
	using FDataAllocator = TConcurrentLinearArrayAllocator<FIOStoreAllocationTag>;
	using FLocalAllocator = TInlineAllocator<10>;
	struct FMappedFile
	{
		TUniquePtr<IMappedFileHandle> MappedFile;
		TArray<TUniquePtr<IMappedFileRegion>, FLocalAllocator> MappedRegions;
		TArray<TArray<uint8, FDataAllocator>, FLocalAllocator> OwnedRegions;
		int32 Cursor = 0;
		bool bLastReadBlockWasOwned = false;
	};
	struct FReadBlocks
	{
		TUniquePtr<IFileHandle> File;
		TArray<TArray<uint8, FDataAllocator>, FLocalAllocator> Blocks;
	};

	static CORE_API TConstArrayView<uint8> ChopBytes(FMappedFile& File, int32 Size);
	static CORE_API TConstArrayView<uint8> ChopBytes(FReadBlocks& File, int32 Size);

	TConstArrayView<uint8> ChopBytes(FEmptyVariantState&, int32 Size)
	{
		return {};
	}

	TConstArrayView<uint8> ChopBytes(int32 Size)
	{
		return Visit([this, Size](auto&& Value) { return ChopBytes(Value, Size); }, Data);
	}

	TVariant<FEmptyVariantState, FMappedFile, FReadBlocks> Data;
};

struct FIoStoreTocResourceView
{
	FIoStoreTocHeader Header;
	TConstArrayView<FIoChunkId> ChunkIds;
	TConstArrayView<FIoOffsetAndLength> ChunkOffsetLengths;
	TConstArrayView<int32> ChunkPerfectHashSeeds;
	TConstArrayView<int32> ChunkIndicesWithoutPerfectHash;
	TConstArrayView<FIoStoreTocCompressedBlockEntry> CompressionBlocks;
	TConstArrayView<FIoStoreEncryptionIV> EncryptionIVs;
	TConstArrayView<FIoStoreEncryptionIV> TocSectionIVs;

	TArray<FName> CompressionMethods;
	FSHAHash SignatureHash;
	TConstArrayView<FSHAHash> ChunkBlockSignatures;
	TConstArrayView<EIoStoreTocPatchFlags> PatchFlags;
	TConstArrayView<uint8> DirectoryIndexBuffer;
	TConstArrayView<FIoStoreTocEntryMeta> ChunkMetas;
	TArray<FIoStoreTocEntryMeta> LegacyChunkMetas; // For Version < EIoStoreTocVersion::ReplaceIoChunkHashWithIoHash otherwise empty
	TConstArrayView<FIoStoreTocSourceHashEntry> SourceHashes;

	TConstArrayView<uint8> EncryptedChunkIds;
	TConstArrayView<uint8> EncryptedDirectoryIndex;
	TConstArrayView<uint8> EncryptedToolingSections;
	bool bDecryptedSections = false;

	const FIoStoreEncryptionIV& GetBlockIV(int32 BlockIndex) const
	{
		return EncryptionIVs[BlockIndex];
	}

	const FIoStoreEncryptionIV& GetDirectoryIndexIV() const
	{
		return EncryptionIVs.Last();
	}

	[[nodiscard]] CORE_API static FIoStatus Read(const TCHAR* TocFilePath, EIoStoreTocReadOptions ReadOptions, FIoStoreTocResourceView& OutTocResource, FIoStoreTocResourceStorage& OutTocResourceStorage);
	[[nodiscard]] CORE_API FIoStoreTocChunkInfo GetTocChunkInfo(int32 TocEntryIndex) const;
	[[nodiscard]] CORE_API FIoStatus DecryptSections(const FAES::FAESKey& Key, FIoStoreTocResourceStorage& Storage);
};

/**
 * Container TOC data.
 */
struct FIoStoreTocResource
{
	enum { CompressionMethodNameLen = 32 };

	FIoStoreTocHeader Header;

	TArray<FIoChunkId> ChunkIds;

	TArray<FIoOffsetAndLength> ChunkOffsetLengths;

	TArray<int32> ChunkPerfectHashSeeds;

	TArray<int32> ChunkIndicesWithoutPerfectHash;

	TArray<FIoStoreTocCompressedBlockEntry> CompressionBlocks;

	TArray<FIoStoreEncryptionIV> EncryptionIVs;

	TArray<FIoStoreEncryptionIV> TocSectionIVs;

	TArray<FName> CompressionMethods;

	FSHAHash SignatureHash;

	TArray<FSHAHash> ChunkBlockSignatures;

	TArray<EIoStoreTocPatchFlags> PatchFlags;

	TArray<uint8> DirectoryIndexBuffer; 

	TArray<FIoStoreTocEntryMeta> ChunkMetas;

	TArray<FIoStoreTocSourceHashEntry> SourceHashes;

	TArray<uint8> EncryptedChunkIds;
	TArray<uint8> EncryptedDirectoryIndex;
	TArray<uint8> EncryptedToolingSections;
	bool bDecryptedSections = false;

	const FIoStoreEncryptionIV& GetBlockIV(int32 BlockIndex) const
	{
		return EncryptionIVs[BlockIndex];
	}

	const FIoStoreEncryptionIV& GetDirectoryIndexIV() const
	{
		return EncryptionIVs.Last();
	}

	[[nodiscard]] CORE_API FIoStoreTocChunkInfo GetTocChunkInfo(int32 TocEntryIndex) const;

	[[nodiscard]] CORE_API FIoStatus DecryptSections(const FAES::FAESKey& Key);

	[[nodiscard]] CORE_API static FIoStoreTocResource BuildResourceFromMappedView(const FIoStoreTocResourceView& View);
	[[nodiscard]] CORE_API static FIoStatus Read(const TCHAR* TocFilePath, EIoStoreTocReadOptions ReadOptions, FIoStoreTocResource& OutTocResource);
	[[nodiscard]] CORE_API static TIoStatusOr<uint64> Write(const TCHAR* TocFilePath, FIoStoreTocResource& TocResource, uint32 CompressionBlockSize, uint64 MaxPartitionSize, const FIoContainerSettings& ContainerSettings);

	[[nodiscard]] CORE_API static uint64 HashChunkIdWithSeed(int32 Seed, const FIoChunkId& ChunkId);

	[[nodiscard]] CORE_API FIoStoreTocResourceView AsView() const;
};

/**
 * This is the next level up from FIoStoreTocResource - it loads the toc but also resolves the directory index so you get
 * filenames. If you don't need that, use FIoStoreTocResource.
*/
class IIoStoreTocReader
{
public:
	virtual const FIoStoreTocResourceView& GetTocResource() const = 0;
	[[nodiscard]] virtual FIoStoreTocChunkInfo GetTocChunkInfo(int32 TocEntryIndex) const = 0;
	CORE_API virtual ~IIoStoreTocReader();

	// Creates an instance for accessing the TOC. The TocFilePath should be a path to the
	// .utoc file (not the ucas or undecorated). 
	CORE_API static TIoStatusOr<TUniquePtr<IIoStoreTocReader>> ReadFromDisk(const TCHAR* TocFilePath, const TMap<FGuid, FAES::FAESKey>& DecryptionKeys);
};

namespace UE::IoStore
{

/**
 * Read and validate only the header of a container TOC.
 * @param	UTocPath	Path to the container TOC (.utoc).
 */
[[nodiscard]] CORE_API TIoStatusOr<FIoStoreTocHeader> TryReadIoContainerTocHeader(const TCHAR* UTocPath);

/** Holds the result of hashing the chunk(s) in a container. */
struct FHashContainerChunksResult
{
	/** Hash of the encoded (compressed and encrypted) chunk, by chunk ID. */
	TMap<FIoChunkId, FIoHash> HashByChunkId;
};

/**
 * Hash the encoded chunk(s) in a container, i.e. the chunk(s) as they are stored in the .ucas.
 * @param	UTocPath		Path to the container TOC (.utoc).
 * @param	DecryptionKeys	Keys by GUID, required when the container TOC has encrypted sections (chunk IDs).
 */
[[nodiscard]] CORE_API TIoStatusOr<FHashContainerChunksResult> HashIoContainerChunks(const TCHAR* UTocPath,
	const TMap<FGuid, FAES::FAESKey>& DecryptionKeys = TMap<FGuid, FAES::FAESKey>());

} // namespace UE::IoStore
