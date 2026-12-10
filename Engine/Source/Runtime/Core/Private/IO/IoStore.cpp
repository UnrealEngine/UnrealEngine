// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/IoStore.h"

#include "Algo/BinarySearch.h"
#include "Algo/IsSorted.h"
#include "Algo/Sort.h"
#include "Async/MappedFileHandle.h"
#include "Containers/Map.h"
#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "IO/IoDirectoryIndex.h"
#include "Misc/AESCTR.h"
#include "Misc/Compression.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Serialization/BufferWriter.h"
#include "Serialization/LargeMemoryReader.h"
#include "Tasks/Task.h"
#include "Templates/UniquePtr.h"

DEFINE_LOG_CATEGORY(LogIoStore);

//////////////////////////////////////////////////////////////////////////

//TRACE_DECLARE_INT_COUNTER(IoStoreAvailableCompressionBuffers, TEXT("IoStore/AvailableCompressionBuffers"));

template<typename ArrayType>
bool WriteArray(IFileHandle* FileHandle, const ArrayType& Array)
{
	return FileHandle->Write(reinterpret_cast<const uint8*>(Array.GetData()), Array.GetTypeSize() * Array.Num());
}

static IEngineCrypto* GetEngineCrypto()
{
	static bool bFeaturesInitialized = false;
	static TArray<IEngineCrypto*> Features;
	if (!bFeaturesInitialized)
	{
		IModularFeatures::FScopedLockModularFeatureList ScopedLockModularFeatureList;
		// bFeaturesInitialized is not atomic so it can have potentially become true since we last checked (except now we're under a lock: IModularFeatures::FScopedLockModularFeatureList, so it will be fine now):
		if (!bFeaturesInitialized)
		{
		    Features = IModularFeatures::Get().GetModularFeatureImplementations<IEngineCrypto>(IEngineCrypto::GetFeatureName());
		    bFeaturesInitialized = true;
		}
	}
	checkf(Features.Num() > 0, TEXT("RSA functionality was used but no modular feature was registered to provide it. Please make sure your project has the PlatformCrypto plugin enabled!"));
	return Features[0];
}

static bool IsSigningEnabled()
{
#if UE_BUILD_SHIPPING
	return FCoreDelegates::GetPakSigningKeysDelegate().IsBound();
#else
	return false;
#endif
}

static FRSAKeyHandle GetPublicSigningKey()
{
	static FRSAKeyHandle PublicKey = InvalidRSAKeyHandle;
	static bool bInitializedPublicKey = false;
	if (!bInitializedPublicKey)
	{
		TDelegate<void(TArray<uint8>&, TArray<uint8>&)>& Delegate = FCoreDelegates::GetPakSigningKeysDelegate();
		if (Delegate.IsBound())
		{
			TArray<uint8> Exponent;
			TArray<uint8> Modulus;
			Delegate.Execute(Exponent, Modulus);
			PublicKey = GetEngineCrypto()->CreateRSAKey(Exponent, TArray<uint8>(), Modulus);
		}
		bInitializedPublicKey = true;
	}

	return PublicKey;
}

static FIoStatus CreateContainerSignature(
	const FRSAKeyHandle PrivateKey,
	const FIoStoreTocHeader& TocHeader,
	TArrayView<const FSHAHash> BlockSignatureHashes,
	TArray<uint8>& OutTocSignature,
	TArray<uint8>& OutBlockSignature)
{
	if (PrivateKey == InvalidRSAKeyHandle)
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Invalid signing key"));
	}

	FSHAHash TocHash, BlocksHash;

	FSHA1::HashBuffer(reinterpret_cast<const uint8*>(&TocHeader), sizeof(FIoStoreTocHeader), TocHash.Hash);
	FSHA1::HashBuffer(BlockSignatureHashes.GetData(), BlockSignatureHashes.Num() * sizeof(FSHAHash), BlocksHash.Hash);

	int32 BytesEncrypted = GetEngineCrypto()->EncryptPrivate(TArrayView<const uint8>(TocHash.Hash, UE_ARRAY_COUNT(FSHAHash::Hash)), OutTocSignature, PrivateKey);

	if (BytesEncrypted < 1)
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Failed to encrypt TOC signature"));
	}

	BytesEncrypted = GetEngineCrypto()->EncryptPrivate(TArrayView<const uint8>(BlocksHash.Hash, UE_ARRAY_COUNT(FSHAHash::Hash)), OutBlockSignature, PrivateKey);

	return BytesEncrypted > 0 ? FIoStatus::Ok : FIoStatus(EIoErrorCode::SignatureError, TEXT("Failed to encrypt block signature"));
}

static FIoStatus ValidateContainerSignature(
	const FRSAKeyHandle PublicKey,
	const FIoStoreTocHeader& TocHeader,
	TArrayView<const FSHAHash> BlockSignatureHashes,
	TArrayView<const uint8> TocSignature,
	TArrayView<const uint8> BlockSignature)
{
	if (PublicKey == InvalidRSAKeyHandle)
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Invalid signing key"));
	}

	TArray<uint8> DecryptedTocHash, DecryptedBlocksHash;

	int32 BytesDecrypted = GetEngineCrypto()->DecryptPublic(TocSignature, DecryptedTocHash, PublicKey);
	if (BytesDecrypted != UE_ARRAY_COUNT(FSHAHash::Hash))
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Failed to decrypt TOC signature"));
	}

	BytesDecrypted = GetEngineCrypto()->DecryptPublic(BlockSignature, DecryptedBlocksHash, PublicKey);
	if (BytesDecrypted != UE_ARRAY_COUNT(FSHAHash::Hash))
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Failed to decrypt block signature"));
	}

	FSHAHash TocHash, BlocksHash;
	FSHA1::HashBuffer(reinterpret_cast<const uint8*>(&TocHeader), sizeof(FIoStoreTocHeader), TocHash.Hash);
	FSHA1::HashBuffer(BlockSignatureHashes.GetData(), BlockSignatureHashes.Num() * sizeof(FSHAHash), BlocksHash.Hash);

	if (FMemory::Memcmp(DecryptedTocHash.GetData(), TocHash.Hash, DecryptedTocHash.Num()) != 0)
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Invalid TOC signature"));
	}

	if (FMemory::Memcmp(DecryptedBlocksHash.GetData(), BlocksHash.Hash, DecryptedBlocksHash.Num()) != 0)
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Invalid block signature"));
	}

	return FIoStatus::Ok;
}

/** Hash of every IV in the TOC: the compression block IVs followed by the TOC section IVs. Either can be empty. */
static FSHAHash HashContainerIVs(TConstArrayView<FIoStoreEncryptionIV> BlockIVs, TConstArrayView<FIoStoreEncryptionIV> TocSectionIVs)
{
	FSHA1 Sha;

	Sha.Update(reinterpret_cast<const uint8*>(BlockIVs.GetData()), BlockIVs.Num() * sizeof(FIoStoreEncryptionIV));
	Sha.Update(reinterpret_cast<const uint8*>(TocSectionIVs.GetData()), TocSectionIVs.Num() * sizeof(FIoStoreEncryptionIV));
	Sha.Final();

	FSHAHash Hash;

	Sha.GetHash(Hash.Hash);

	return Hash;
}

/**
 * Signs every IV in the TOC, separately from the header and block signatures. EIoStoreTocVersion::EncryptedTocSections and later.
 */
static FIoStatus CreateContainerIVSignature(const FRSAKeyHandle PrivateKey, TConstArrayView<FIoStoreEncryptionIV> BlockIVs, TConstArrayView<FIoStoreEncryptionIV> TocSectionIVs,
						TArray<uint8>& OutIVSignature)
{
	if (PrivateKey == InvalidRSAKeyHandle)
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Invalid signing key"));
	}

	const FSHAHash IVsHash = HashContainerIVs(BlockIVs, TocSectionIVs);
	const int32 BytesEncrypted = GetEngineCrypto()->EncryptPrivate(TArrayView<const uint8>(IVsHash.Hash, UE_ARRAY_COUNT(FSHAHash::Hash)), OutIVSignature, PrivateKey);

	return BytesEncrypted > 0 ? FIoStatus::Ok : FIoStatus(EIoErrorCode::SignatureError, TEXT("Failed to encrypt IV signature"));
}

static FIoStatus ValidateContainerIVSignature(const FRSAKeyHandle PublicKey, TConstArrayView<FIoStoreEncryptionIV> BlockIVs, TConstArrayView<FIoStoreEncryptionIV> TocSectionIVs,
						TArrayView<const uint8> IVSignature)
{
	if (PublicKey == InvalidRSAKeyHandle)
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Invalid signing key"));
	}

	TArray<uint8> DecryptedIVsHash;
	const int32 BytesDecrypted = GetEngineCrypto()->DecryptPublic(IVSignature, DecryptedIVsHash, PublicKey);

	if (BytesDecrypted != UE_ARRAY_COUNT(FSHAHash::Hash))
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Failed to decrypt IV signature"));
	}

	const FSHAHash IVsHash = HashContainerIVs(BlockIVs, TocSectionIVs);

	if (FMemory::Memcmp(DecryptedIVsHash.GetData(), IVsHash.Hash, DecryptedIVsHash.Num()) != 0)
	{
		return FIoStatus(EIoErrorCode::SignatureError, TEXT("Invalid IV signature"));
	}

	return FIoStatus::Ok;
}

class FIoStoreTocReader : public IIoStoreTocReader
{
public:
	FIoStoreTocReader()
	{
		FMemory::Memzero(&Toc.Header, sizeof(FIoStoreTocHeader));
	}
	virtual ~FIoStoreTocReader() = default;

	[[nodiscard]] FIoStatus Read(const TCHAR* TocFilePath, const TMap<FGuid, FAES::FAESKey>& DecryptionKeys)
	{
		FIoStatus TocStatus = FIoStoreTocResourceView::Read(TocFilePath, EIoStoreTocReadOptions::ReadAll, Toc, TocStorage);
		if (!TocStatus.IsOk())
		{
			return TocStatus;
		}

		if (EnumHasAnyFlags(Toc.Header.ContainerFlags, EIoContainerFlags::Encrypted))
		{
			const FAES::FAESKey* FindKey = DecryptionKeys.Find(Toc.Header.EncryptionKeyGuid);

			if (!FindKey)
			{
				return FIoStatusBuilder(EIoErrorCode::FileOpenFailed) << TEXT("Missing decryption key for IoStore container file '") << TocFilePath << TEXT("'");
			}

			DecryptionKey = *FindKey;

			FIoStatus DecryptStatus = Toc.DecryptSections(DecryptionKey, TocStorage);

			if (!DecryptStatus.IsOk())
			{
				return DecryptStatus;
			}
		}

		ChunkIdToIndex.Empty(Toc.ChunkIds.Num());

		for (int32 ChunkIndex = 0; ChunkIndex < Toc.ChunkIds.Num(); ++ChunkIndex)
		{
			ChunkIdToIndex.Add(Toc.ChunkIds[ChunkIndex], ChunkIndex);
		}

		if (EnumHasAnyFlags(Toc.Header.ContainerFlags, EIoContainerFlags::Indexed) &&
			Toc.DirectoryIndexBuffer.Num() > 0)
		{
			FIoStatus DirectoryIndexStatus = DirectoryIndexReader.Initialize(Toc.DirectoryIndexBuffer, FAES::FAESKey());

			if (!DirectoryIndexStatus.IsOk())
			{
				return DirectoryIndexStatus;
			}
			DirectoryIndexReader.IterateDirectoryIndex(
				FIoDirectoryIndexHandle::RootDirectory(),
				TEXT(""),
				[this](FStringView Filename, uint32 TocEntryIndex) -> bool
				{
					AddFileName(TocEntryIndex, Filename);
					return true;
				});
		}

		return TocStatus;
	}


	const FIoStoreTocResourceView& GetTocResource() const override
	{
		return Toc;
	}

	const FAES::FAESKey& GetDecryptionKey() const
	{
		return DecryptionKey;
	}

	const FIoDirectoryIndexReader& GetDirectoryIndexReader() const
	{
		return DirectoryIndexReader;
	}

	const int32* GetTocEntryIndex(const FIoChunkId& ChunkId) const
	{
		return ChunkIdToIndex.Find(ChunkId);
	}

	const FIoOffsetAndLength* GetOffsetAndLength(const FIoChunkId& ChunkId) const
	{
		if (const int32* Index = ChunkIdToIndex.Find(ChunkId))
		{
			return &Toc.ChunkOffsetLengths[*Index];
		}

		return nullptr;
	}

	FIoStoreTocChunkInfo GetTocChunkInfo(int32 TocEntryIndex) const override
	{
		FIoStoreTocChunkInfo ChunkInfo = Toc.GetTocChunkInfo(TocEntryIndex);

		if (const FString* FileName = IndexToFileName.Find(TocEntryIndex); FileName != nullptr)
		{
			ChunkInfo.FileName = *FileName;
			ChunkInfo.bHasValidFileName = true;
		}
		else
		{
			ChunkInfo.FileName = FString::Printf(TEXT("<%s>"), *LexToString(ChunkInfo.ChunkType));
			ChunkInfo.bHasValidFileName = false;
		}
		return ChunkInfo;
	}

private:
	void AddFileName(int32 TocEntryIndex, FStringView Filename)
	{
		IndexToFileName.Add(TocEntryIndex, FString(Filename));
	}

	FIoStoreTocResourceView Toc;
	FIoStoreTocResourceStorage TocStorage;
	FIoDirectoryIndexReader DirectoryIndexReader;
	FAES::FAESKey DecryptionKey;
	TMap<FIoChunkId, int32> ChunkIdToIndex;
	TMap<int32, FString> IndexToFileName;
};

IIoStoreTocReader::~IIoStoreTocReader() = default;

/* static */ TIoStatusOr<TUniquePtr<IIoStoreTocReader>> IIoStoreTocReader::ReadFromDisk(const TCHAR* TocFilePath, const TMap<FGuid, FAES::FAESKey>& DecryptionKeys)
{
	TUniquePtr<IIoStoreTocReader> TocReader = MakeUnique<FIoStoreTocReader>();
	FIoStatus Result = ((FIoStoreTocReader*)TocReader.Get())->Read(TocFilePath, DecryptionKeys);
	if (Result != FIoStatus::Ok)
	{
		return Result;
	}
	return TocReader;
}

/**
 * Finds the source hash recorded for a chunk, or its payload hash when the two are the same.
 *
 * A flagged chunk with no entry means the container is inconsistent. The writer only checks that the
 * number of flagged chunks matches the size of the table, so a missing chunk id can still reach here.
 * Falling back costs a reference chunk database or DDC miss rather than letting data built from
 * different inputs be reused, so reading continues after reporting it.
 */
template<typename T>
static FIoHash FindSourceHashInternal(const T& Toc, const FIoChunkId& ChunkId, const FIoStoreTocEntryMeta& Meta)
{
	if (!EnumHasAnyFlags(Meta.Flags, FIoStoreTocEntryMetaFlags::HasSourceHash))
	{
		return Meta.IoChunkHash;
	}

	const int32 EntryIndex = Algo::LowerBoundBy(Toc.SourceHashes, ChunkId, &FIoStoreTocSourceHashEntry::ChunkId);
	if (Toc.SourceHashes.IsValidIndex(EntryIndex) && Toc.SourceHashes[EntryIndex].ChunkId == ChunkId)
	{
		return Toc.SourceHashes[EntryIndex].SourceHash;
	}

	static std::atomic_bool bHasReportedMissingSourceHash = false;
	if (!bHasReportedMissingSourceHash.exchange(true))
	{
		UE_LOGF(LogIoStore, Warning,
			"Chunk '%ls' is flagged as having a source hash but the container has no entry for it. "
			"Chunks built after cooking will be treated as having no distinct source, disabling reference chunk and DDC reuse for them.",
			*LexToString(ChunkId));
	}

	return Meta.IoChunkHash;
}

template<typename T>
static FIoStoreTocChunkInfo GetTocChunkInfoInternal(const T& Toc, int32 TocEntryIndex)
{
	checkf(Toc.ChunkMetas.IsValidIndex(TocEntryIndex),
		TEXT("Chunk meta data is required to describe a chunk, read the TOC with EIoStoreTocReadOptions::ReadTocMeta"));

	const FIoStoreTocEntryMeta& Meta = Toc.ChunkMetas[TocEntryIndex];
	const FIoOffsetAndLength& OffsetLength = Toc.ChunkOffsetLengths[TocEntryIndex];

	const bool bIsContainerCompressed = EnumHasAnyFlags(Toc.Header.ContainerFlags, EIoContainerFlags::Compressed);

	FIoStoreTocChunkInfo ChunkInfo;
	ChunkInfo.Id = Toc.ChunkIds[TocEntryIndex];
	ChunkInfo.ChunkType = ChunkInfo.Id.GetChunkType();
	ChunkInfo.IoChunkHash = Meta.IoChunkHash;
	ChunkInfo.SourceHash = FindSourceHashInternal(Toc, ChunkInfo.Id, Meta);
	ChunkInfo.bHasValidFileName = false;
	ChunkInfo.bIsCompressed = EnumHasAnyFlags(Meta.Flags, FIoStoreTocEntryMetaFlags::Compressed);
	ChunkInfo.bIsMemoryMapped = EnumHasAnyFlags(Meta.Flags, FIoStoreTocEntryMetaFlags::MemoryMapped);
	ChunkInfo.bForceUncompressed = bIsContainerCompressed && !EnumHasAnyFlags(Meta.Flags, FIoStoreTocEntryMetaFlags::Compressed);
	ChunkInfo.Offset = OffsetLength.GetOffset();
	ChunkInfo.Size = OffsetLength.GetLength();

	const uint64 CompressionBlockSize = Toc.Header.CompressionBlockSize;
	int32 FirstBlockIndex = int32(ChunkInfo.Offset / CompressionBlockSize);
	int32 LastBlockIndex = int32((Align(ChunkInfo.Offset + ChunkInfo.Size, CompressionBlockSize) - 1) / CompressionBlockSize);

	ChunkInfo.CompressedSize = 0;
	ChunkInfo.PartitionIndex = -1;
	ChunkInfo.SizeOnDisk = 0;
	if (!Toc.CompressionBlocks.IsValidIndex(FirstBlockIndex) || !Toc.CompressionBlocks.IsValidIndex(LastBlockIndex))
	{
		ChunkInfo.NumCompressedBlocks = 0;
		ChunkInfo.OffsetOnDisk = 0;
		return ChunkInfo;
	}

	ChunkInfo.NumCompressedBlocks = LastBlockIndex - FirstBlockIndex + 1;
	ChunkInfo.OffsetOnDisk = Toc.CompressionBlocks[FirstBlockIndex].GetOffset();
	for (int32 BlockIndex = FirstBlockIndex; BlockIndex <= LastBlockIndex; ++BlockIndex)
	{
		const FIoStoreTocCompressedBlockEntry& CompressionBlock = Toc.CompressionBlocks[BlockIndex];
		ChunkInfo.CompressedSize += CompressionBlock.GetCompressedSize();
		ChunkInfo.SizeOnDisk += Align(CompressionBlock.GetCompressedSize(), FAES::AESBlockSize);
		if (ChunkInfo.PartitionIndex < 0)
		{
			ChunkInfo.PartitionIndex = int32(CompressionBlock.GetOffset() / Toc.Header.PartitionSize);
		}
	}
	return ChunkInfo;
}

FIoStoreTocChunkInfo FIoStoreTocResourceView::GetTocChunkInfo(int32 TocEntryIndex) const
{
	return GetTocChunkInfoInternal(*this, TocEntryIndex);
}

class FIoStoreReaderImpl
{
public:
	FIoStoreReaderImpl()
	{

	}

	//
	// GenericPlatformFile isn't designed around a lot of jobs throwing accesses at it, so instead we 
	// use IFileHandle directly and round robin between a number of file handles in order to saturate
	// year 2022 ssd drives. For a file hot in the windows file cache, you can get 4+ GB/s with as few as 
	// 4 file handles, however for a cold file you need upwards of 32 in order to reach ~1.5 GB/s. This is
	// low because IoStoreReader (note: not IoDispatcher!) reads are comparatively small - at most you're reading compression block sized
	// chunks when uncompressed, however with Oodle those get cut by ~half, so with a default block size
	// of 64kb, reads are generally less than 32kb, which is tough to use and get full ssd bandwidth out of.
	//
	static constexpr uint32 NumHandlesPerFile = 12;
	struct FContainerFileAccess
	{
		FCriticalSection HandleLock[NumHandlesPerFile];
		IFileHandle* Handle[NumHandlesPerFile];
		std::atomic_uint32_t NextHandleIndex{0};
		bool bValid = false;

		FContainerFileAccess(IPlatformFile& Ipf, const TCHAR* ContainerFileName)
		{
			bValid = true;
			for (uint32 i=0; i < NumHandlesPerFile; i++)
			{
				Handle[i] = Ipf.OpenRead(ContainerFileName);
				if (Handle[i] == nullptr)
				{
					bValid = false;
				}
			}
		}

		~FContainerFileAccess()
		{
			for (int32 Index = 0; Index < NumHandlesPerFile; Index++)
			{
				if (Handle[Index] != nullptr)
				{
					delete Handle[Index];
					Handle[Index] = nullptr;
				}
			}
		}

		bool IsValid() const { return bValid; }
	};
	

	// Kick off an async read from the iostore container, rotating between the file handles for the partition.
	UE::Tasks::FTask StartAsyncRead(int32 InPartitionIndex, int64 InPartitionOffset, int64 InReadAmount, uint8* OutBuffer, std::atomic_bool* OutSuccess) const
	{
		return UE::Tasks::Launch(TEXT("FIoStoreReader_AsyncRead"), [this, InPartitionIndex, InPartitionOffset, OutBuffer, InReadAmount, OutSuccess]() mutable
		{
			FContainerFileAccess* ContainerFileAccess = this->ContainerFileAccessors[InPartitionIndex].Get();

			// Round robin between the file handles. Since we are always reading blocks, everything is ~roughly~ the same
			// size so we don't have to worry about a single huge read backing up one handle.
			uint32 OurIndex = ContainerFileAccess->NextHandleIndex.fetch_add(1);
			OurIndex %= NumHandlesPerFile;

			// Each file handle can only be touched by one task at a time. We use an OS lock so that the OS scheduler
			// knows we're in a wait state and who we're waiting on.
			//
			// CAUTION if any overload of IFileHandle launches tasks (... unlikely ...) this could deadlock if NumHandlesPerFile is more
			// than the number of worker threads, as the OS lock will not do task retraction.
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FIoStoreReader_StartAsyncRead_Lock);
				ContainerFileAccess->HandleLock[OurIndex].Lock();
			}

			bool bReadSucceeded;
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FIoStoreReader_StartAsyncRead_SeekAndRead);
				ContainerFileAccess->Handle[OurIndex]->Seek(InPartitionOffset);
				bReadSucceeded = ContainerFileAccess->Handle[OurIndex]->Read(OutBuffer, InReadAmount);
			}

			OutSuccess->store(bReadSucceeded);
			ContainerFileAccess->HandleLock[OurIndex].Unlock();
		});
	}

	[[nodiscard]] FIoStatus Initialize(FStringView InContainerPath, const TMap<FGuid, FAES::FAESKey>& InDecryptionKeys)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FIoStoreReader::Initialize);
		ContainerPath = InContainerPath;

		TStringBuilder<256> TocFilePath;
		TocFilePath.Append(InContainerPath);
		TocFilePath.Append(TEXT(".utoc"));

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FIoStoreReader::ReadToc);
			FIoStatus TocStatus = TocReader.Read(*TocFilePath, InDecryptionKeys);
			if (!TocStatus.IsOk())
			{
				return TocStatus;
			}
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FIoStoreReader::GenerateContainerFileAccessors);
			const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();

			IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();
			ContainerFileAccessors.Reserve(TocResource.Header.PartitionCount);
			for (uint32 PartitionIndex = 0; PartitionIndex < TocResource.Header.PartitionCount; ++PartitionIndex)
			{
				TStringBuilder<256> ContainerFilePath;
				ContainerFilePath.Append(InContainerPath);
				if (PartitionIndex > 0)
				{
					ContainerFilePath.Append(FString::Printf(TEXT("_s%d"), PartitionIndex));
				}
				ContainerFilePath.Append(TEXT(".ucas"));

				ContainerFileAccessors.Emplace(new FContainerFileAccess(Ipf, *ContainerFilePath));
				// Use -> not . here: TUniquePtr::IsValid only checks non-null (always true after Emplace<new>).
				// The FCFA::IsValid() check is what tells us whether file handles opened successfully.
				if (ContainerFileAccessors.Last()->IsValid() == false)
				{
					return FIoStatusBuilder(EIoErrorCode::FileOpenFailed) << TEXT("Failed to open IoStore container file '") << *TocFilePath << TEXT("'");
				}
			}
		}

		return FIoStatus::Ok;
	}

	FIoContainerId GetContainerId() const
	{
		return TocReader.GetTocResource().Header.ContainerId;
	}

	uint32 GetVersion() const
	{
		return TocReader.GetTocResource().Header.Version;
	}

	EIoContainerFlags GetContainerFlags() const
	{
		return TocReader.GetTocResource().Header.ContainerFlags;
	}

	FGuid GetEncryptionKeyGuid() const
	{
		return TocReader.GetTocResource().Header.EncryptionKeyGuid;
	}

	EIoEncryptionMethod GetEncryptionMethod() const
	{
		return TocReader.GetTocResource().Header.EncryptionMethod;
	}

	FString GetContainerName() const
	{
		return FPaths::GetBaseFilename(ContainerPath);
	}

	int32 GetChunkCount() const 
	{
		return TocReader.GetTocResource().ChunkIds.Num();
	}

	void EnumerateChunks(TFunction<bool(FIoStoreTocChunkInfo&&)>&& Callback) const
	{
		const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();

		for (int32 ChunkIndex = 0; ChunkIndex < TocResource.ChunkIds.Num(); ++ChunkIndex)
		{
			FIoStoreTocChunkInfo ChunkInfo = TocReader.GetTocChunkInfo(ChunkIndex);
			if (!Callback(MoveTemp(ChunkInfo)))
			{
				break;
			}
		}
	}

	TIoStatusOr<FIoStoreTocChunkInfo> GetChunkInfo(const FIoChunkId& ChunkId) const
	{
		const int32* TocEntryIndex = TocReader.GetTocEntryIndex(ChunkId);
		if (TocEntryIndex)
		{
			return TocReader.GetTocChunkInfo(*TocEntryIndex);
		}
		else
		{
			return FIoStatus(EIoErrorCode::UnknownChunkID, FString::Printf(TEXT("Unknown chunk ID '%s'"), *LexToString(ChunkId)));
		}
	}

	TIoStatusOr<FIoStoreTocChunkInfo> GetChunkInfo(const uint32 TocEntryIndex) const
	{
		const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();

		if (TocEntryIndex < uint32(TocResource.ChunkIds.Num()))
		{
			return TocReader.GetTocChunkInfo(TocEntryIndex);
		}
		else
		{
			return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Invalid TocEntryIndex"));
		}
	}

	UE::Tasks::TTask<TIoStatusOr<FIoBuffer>> ReadAsync(const FIoChunkId& ChunkId, const FIoReadOptions& Options) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ReadChunkAsync);

		struct FState
		{
			TArray64<uint8> CompressedBuffer;
			uint64 CompressedSize = 0;
			uint64 UncompressedSize = 0;
			TOptional<FIoBuffer> UncompressedBuffer;
			std::atomic_bool bReadSucceeded {false};
			std::atomic_bool bUncompressFailed { false };
		};

		const FIoOffsetAndLength* OffsetAndLength = TocReader.GetOffsetAndLength(ChunkId);
		if (!OffsetAndLength )
		{
			// Currently there's no way to make a task with a valid result that just emplaces
			// without running.
			return UE::Tasks::Launch(TEXT("FIoStoreRead_Error"), 
				[ChunkId] { return TIoStatusOr<FIoBuffer>(FIoStatus(EIoErrorCode::UnknownChunkID, FString::Printf(TEXT("Unknown chunk ID '%s'"), *LexToString(ChunkId)))); },
				UE::Tasks::ETaskPriority::Normal,
				UE::Tasks::EExtendedTaskPriority::Inline); // force execution on this thread
		}

		const uint64 RequestedOffset = Options.GetOffset();
		const uint64 ResolvedOffset = OffsetAndLength->GetOffset() + RequestedOffset;
		const uint64 ResolvedSize = RequestedOffset <= OffsetAndLength->GetLength() ? FMath::Min(Options.GetSize(), OffsetAndLength->GetLength() - RequestedOffset) : 0;
		const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();
		const uint64 CompressionBlockSize = TocResource.Header.CompressionBlockSize;
		const int32 FirstBlockIndex = int32(ResolvedOffset / CompressionBlockSize);
		const int32 LastBlockIndex = int32((Align(ResolvedOffset + ResolvedSize, CompressionBlockSize) - 1) / CompressionBlockSize);
		const int32 BlockCount = LastBlockIndex - FirstBlockIndex + 1;
		if (!BlockCount)
		{
			// Currently there's no way to make a task with a valid result that just emplaces
			// without running.
			return UE::Tasks::Launch(TEXT("FIoStoreRead_Empty"),
				[] { return TIoStatusOr<FIoBuffer>(); },
				UE::Tasks::ETaskPriority::Normal,
				UE::Tasks::EExtendedTaskPriority::Inline); // force execution on this thread
		}
		const FIoStoreTocCompressedBlockEntry& FirstBlock = TocResource.CompressionBlocks[FirstBlockIndex];
		const FIoStoreTocCompressedBlockEntry& LastBlock = TocResource.CompressionBlocks[LastBlockIndex];
		const int32 PartitionIndex = static_cast<int32>(FirstBlock.GetOffset() / TocResource.Header.PartitionSize);
		check(static_cast<int32>(LastBlock.GetOffset() / TocResource.Header.PartitionSize) == PartitionIndex);
		const uint64 ReadStartOffset = FirstBlock.GetOffset() % TocResource.Header.PartitionSize;
		const uint64 ReadEndOffset = (LastBlock.GetOffset() + Align(LastBlock.GetCompressedSize(), FAES::AESBlockSize)) % TocResource.Header.PartitionSize;
		FState* State = new FState();
		State->CompressedSize = ReadEndOffset - ReadStartOffset;
		State->UncompressedSize = ResolvedSize;
		State->CompressedBuffer.AddUninitialized(State->CompressedSize);
		State->UncompressedBuffer.Emplace(State->UncompressedSize);

		UE::Tasks::FTask ReadJob = StartAsyncRead(PartitionIndex, ReadStartOffset, (int32)State->CompressedSize, State->CompressedBuffer.GetData(), &State->bReadSucceeded);

		UE::Tasks::TTask<TIoStatusOr<FIoBuffer>> ReturnTask = UE::Tasks::Launch(TEXT("FIoStoreReader::AsyncRead"), [this, State, PartitionIndex, CompressionBlockSize, ResolvedOffset, FirstBlockIndex, LastBlockIndex, ResolvedSize, ReadStartOffset, &TocResource]()
		{			
			UE::Tasks::FTaskEvent DecompressionDoneEvent(TEXT("FIoStoreReader::DecompressionDone"));

			uint64 CompressedSourceOffset = 0;
			uint64 UncompressedDestinationOffset = 0;
			uint64 OffsetInBlock = ResolvedOffset % CompressionBlockSize;
			uint64 RemainingSize = ResolvedSize;
			for (int32 BlockIndex = FirstBlockIndex; BlockIndex <= LastBlockIndex; ++BlockIndex)
			{
				UE::Tasks::FTask DecompressBlockTask = UE::Tasks::Launch(TEXT("FIoStoreReader::Decompress"), [this, State, BlockIndex, CompressedSourceOffset, UncompressedDestinationOffset, OffsetInBlock, RemainingSize]()
				{
					if (State->bReadSucceeded)
					{
						uint8* CompressedSource = State->CompressedBuffer.GetData() + CompressedSourceOffset;
						uint8* UncompressedDestination = State->UncompressedBuffer->Data() + UncompressedDestinationOffset;
						const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();
						const FIoStoreTocCompressedBlockEntry& CompressionBlock = TocResource.CompressionBlocks[BlockIndex];
						const uint32 RawSize = Align(CompressionBlock.GetCompressedSize(), FAES::AESBlockSize);
						const uint32 UncompressedSize = CompressionBlock.GetUncompressedSize();
						FName CompressionMethod = TocResource.CompressionMethods[CompressionBlock.GetCompressionMethodIndex()];
						if (EnumHasAnyFlags(TocResource.Header.ContainerFlags, EIoContainerFlags::Encrypted))
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(Decrypt);
							check(CompressedSource + RawSize <= State->CompressedBuffer.GetData() + State->CompressedSize);
							DecryptBlock(CompressedSource, RawSize, BlockIndex);
						}
						if (CompressionMethod.IsNone())
						{
							check(UncompressedDestination + UncompressedSize - OffsetInBlock <= State->UncompressedBuffer->Data() + State->UncompressedBuffer->DataSize());
							FMemory::Memcpy(UncompressedDestination, CompressedSource + OffsetInBlock, UncompressedSize - OffsetInBlock);
						}
						else
						{
							bool bUncompressed;
							if (OffsetInBlock || RemainingSize < UncompressedSize)
							{
								TArray<uint8> TempBuffer;
								TempBuffer.SetNumUninitialized(UncompressedSize);
								bUncompressed = FCompression::UncompressMemory(CompressionMethod, TempBuffer.GetData(), UncompressedSize, CompressedSource, CompressionBlock.GetCompressedSize());
								uint64 CopySize = FMath::Min<uint64>(UncompressedSize - OffsetInBlock, RemainingSize);
								FMemory::Memcpy(UncompressedDestination, TempBuffer.GetData() + OffsetInBlock, CopySize);
							}
							else
							{
								check(UncompressedDestination + UncompressedSize <= State->UncompressedBuffer->Data() + State->UncompressedBuffer->DataSize());
								bUncompressed = FCompression::UncompressMemory(CompressionMethod, UncompressedDestination, UncompressedSize, CompressedSource, CompressionBlock.GetCompressedSize());
							}
							if (!bUncompressed)
							{
								State->bUncompressFailed = true;
							}
						}
					} // end if read succeeded

				}); // end decompression lambda

				DecompressionDoneEvent.AddPrerequisites(DecompressBlockTask);

				const FIoStoreTocCompressedBlockEntry& CompressionBlock = TocResource.CompressionBlocks[BlockIndex];
				const uint32 RawSize = Align(CompressionBlock.GetCompressedSize(), FAES::AESBlockSize);
				CompressedSourceOffset += RawSize;
				UncompressedDestinationOffset += CompressionBlock.GetUncompressedSize();
				RemainingSize -= CompressionBlock.GetUncompressedSize();
				OffsetInBlock = 0;
			} // end for each block

			// Unlock the event so we're now only waiting on the prerequisites
			DecompressionDoneEvent.Trigger();
			// Wait for everything and potentially help with the decompression tasks by retraction.
			DecompressionDoneEvent.Wait();

			TIoStatusOr<FIoBuffer> Result;
			if (State->bReadSucceeded == false)
			{
				Result = FIoStatus(EIoErrorCode::ReadError, TEXT("Failed reading chunk from container file"));
			}
			else if (State->bUncompressFailed)
			{
				Result = FIoStatus(EIoErrorCode::ReadError, TEXT("Failed uncompressing chunk"));
			}
			else
			{
				Result = State->UncompressedBuffer.GetValue();
			}
			delete State;

			return Result;
		}, UE::Tasks::Prerequisites(ReadJob)); // end read and compress lambda launch

		return ReturnTask;
	} // end ReadAsync

	TIoStatusOr<FIoBuffer> Read(const FIoChunkId& ChunkId, const FIoReadOptions& Options) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ReadChunk);

		const FIoOffsetAndLength* OffsetAndLength = TocReader.GetOffsetAndLength(ChunkId);
		if (!OffsetAndLength)
		{
			return FIoStatus(EIoErrorCode::UnknownChunkID, FString::Printf(TEXT("Unknown chunk ID '%s'"), *LexToString(ChunkId)));
		}

		uint64 RequestedOffset = Options.GetOffset();
		uint64 ResolvedOffset = OffsetAndLength->GetOffset() + RequestedOffset;
		uint64 ResolvedSize = 0;
		if (RequestedOffset <= OffsetAndLength->GetLength())
		{
			ResolvedSize = FMath::Min(Options.GetSize(), OffsetAndLength->GetLength() - RequestedOffset);
		}

		const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();
		const uint64 CompressionBlockSize = TocResource.Header.CompressionBlockSize;
		FIoBuffer UncompressedBuffer(ResolvedSize);
		if (ResolvedSize == 0)
		{
			return UncompressedBuffer;
		}

		// From here on we are reading / decompressing at least one block.

		// We try to overlap the IO for the next block with the decrypt/decompress for the current
		// block, which requires two IO buffers:
		TArray<uint8> CompressedBuffers[2];
		std::atomic_bool AsyncReadSucceeded[2];

		int32 FirstBlockIndex = int32(ResolvedOffset / CompressionBlockSize);
		int32 LastBlockIndex = int32((Align(ResolvedOffset + ResolvedSize, CompressionBlockSize) - 1) / CompressionBlockSize);

		// Lambda to kick off a read with a sufficient output buffer.
		auto LaunchBlockRead = [&TocResource, this](int32 BlockIndex, TArray<uint8>& DestinationBuffer, std::atomic_bool* OutReadSucceeded)
		{
			const uint64 CompressionBlockSize = TocResource.Header.CompressionBlockSize;
			const FIoStoreTocCompressedBlockEntry& CompressionBlock = TocResource.CompressionBlocks[BlockIndex];

			// CompressionBlockSize is technically the _uncompresseed_ block size, however it's a good
			// size to use for reuse as block compression can vary wildly and we want to be able to
			// read blocks that happen to be uncompressed.
			uint32 SizeForDecrypt = Align(CompressionBlock.GetCompressedSize(), FAES::AESBlockSize);
			uint32 CompressedBufferSizeNeeded = FMath::Max(uint32(CompressionBlockSize), SizeForDecrypt);

			if (uint32(DestinationBuffer.Num()) < CompressedBufferSizeNeeded)
			{
				DestinationBuffer.SetNumUninitialized(CompressedBufferSizeNeeded);
			}

			int32 PartitionIndex = int32(CompressionBlock.GetOffset() / TocResource.Header.PartitionSize);
			int64 PartitionOffset = int64(CompressionBlock.GetOffset() % TocResource.Header.PartitionSize);
			return StartAsyncRead(PartitionIndex, PartitionOffset, SizeForDecrypt, DestinationBuffer.GetData(), OutReadSucceeded);
		};


		// Kick off the first async read
		UE::Tasks::FTask NextReadRequest;
		uint8 NextReadBufferIndex = 0;
		NextReadRequest = LaunchBlockRead(FirstBlockIndex, CompressedBuffers[NextReadBufferIndex], &AsyncReadSucceeded[NextReadBufferIndex]);

		uint64 UncompressedDestinationOffset = 0;
		uint64 OffsetInBlock = ResolvedOffset % CompressionBlockSize;
		uint64 RemainingSize = ResolvedSize;
		TArray<uint8> TempBuffer;
		for (int32 BlockIndex = FirstBlockIndex; BlockIndex <= LastBlockIndex; ++BlockIndex)
		{
			// Kick off the next block's IO if there is one
			UE::Tasks::FTask ReadRequest(MoveTemp(NextReadRequest));
			uint8 OurBufferIndex = NextReadBufferIndex;
			if (BlockIndex + 1 <= LastBlockIndex)
			{
				NextReadBufferIndex = NextReadBufferIndex ^ 1;
				NextReadRequest = LaunchBlockRead(BlockIndex + 1, CompressedBuffers[NextReadBufferIndex], &AsyncReadSucceeded[NextReadBufferIndex]);
			}

			// Now, wait for _our_ block's IO
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(WaitForIo);
				ReadRequest.Wait();
			}

			if (AsyncReadSucceeded[OurBufferIndex] == false)
			{
				return FIoStatus(EIoErrorCode::ReadError, TEXT("Failed async read in FIoStoreReader::ReadCompressed"));
			}

			const FIoStoreTocCompressedBlockEntry& CompressionBlock = TocResource.CompressionBlocks[BlockIndex];

			// This also happened in the LaunchBlockRead call, so we know the buffer has the necessary size.
			uint32 RawSize = Align(CompressionBlock.GetCompressedSize(), FAES::AESBlockSize);
			if (EnumHasAnyFlags(TocResource.Header.ContainerFlags, EIoContainerFlags::Encrypted))
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(Decrypt);
				DecryptBlock(CompressedBuffers[OurBufferIndex].GetData(), RawSize, BlockIndex);
			}

			FName CompressionMethod = TocResource.CompressionMethods[CompressionBlock.GetCompressionMethodIndex()];
			uint8* UncompressedDestination = UncompressedBuffer.Data() + UncompressedDestinationOffset;
			const uint32 UncompressedSize = CompressionBlock.GetUncompressedSize();
			if (CompressionMethod.IsNone())
			{
				uint64 CopySize = FMath::Min<uint64>(UncompressedSize - OffsetInBlock, RemainingSize);
				check(UncompressedDestination + CopySize <= UncompressedBuffer.Data() + UncompressedBuffer.DataSize());
				FMemory::Memcpy(UncompressedDestination, CompressedBuffers[OurBufferIndex].GetData() + OffsetInBlock, CopySize);
				UncompressedDestinationOffset += CopySize;
				RemainingSize -= CopySize;
			}
			else
			{
				bool bUncompressed;
				if (OffsetInBlock || RemainingSize < UncompressedSize)
				{
					// If this block is larger than the amount of data actually requested, decompress to a temp
					// buffer and then copy out. Should never happen when reading the entire chunk.
					TempBuffer.SetNumUninitialized(UncompressedSize);
					bUncompressed = FCompression::UncompressMemory(CompressionMethod, TempBuffer.GetData(), UncompressedSize, CompressedBuffers[OurBufferIndex].GetData(), CompressionBlock.GetCompressedSize());
					uint64 CopySize = FMath::Min<uint64>(UncompressedSize - OffsetInBlock, RemainingSize);
					check(UncompressedDestination + CopySize <= UncompressedBuffer.Data() + UncompressedBuffer.DataSize());
					FMemory::Memcpy(UncompressedDestination, TempBuffer.GetData() + OffsetInBlock, CopySize);
					UncompressedDestinationOffset += CopySize;
					RemainingSize -= CopySize;
				}
				else
				{
					check(UncompressedDestination + UncompressedSize <= UncompressedBuffer.Data() + UncompressedBuffer.DataSize());
					bUncompressed = FCompression::UncompressMemory(CompressionMethod, UncompressedDestination, UncompressedSize, CompressedBuffers[OurBufferIndex].GetData(), CompressionBlock.GetCompressedSize());
					UncompressedDestinationOffset += UncompressedSize;
					RemainingSize -= UncompressedSize;
				}
				if (!bUncompressed)
				{
					return FIoStatus(EIoErrorCode::ReadError, TEXT("Failed uncompressing chunk"));
				}
			}
			OffsetInBlock = 0;
		}
		return UncompressedBuffer;
	}

	TIoStatusOr<FIoStoreCompressedReadResult> ReadCompressed(const FIoChunkId& ChunkId, const FIoReadOptions& Options, bool bDecrypt) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ReadChunkCompressed);

		// Find where in the virtual file the chunk exists.
		const FIoOffsetAndLength* OffsetAndLength = TocReader.GetOffsetAndLength(ChunkId);
		if (!OffsetAndLength)
		{
			return FIoStatus(EIoErrorCode::UnknownChunkID, FString::Printf(TEXT("Unknown chunk ID '%s'"), *LexToString(ChunkId)));
		}

		// Combine with offset/size requested by the reader.
		uint64 RequestedOffset = Options.GetOffset();
		uint64 ResolvedOffset = OffsetAndLength->GetOffset() + RequestedOffset;
		uint64 ResolvedSize = 0;
		if (RequestedOffset <= OffsetAndLength->GetLength())
		{
			ResolvedSize = FMath::Min(Options.GetSize(), OffsetAndLength->GetLength() - RequestedOffset);
		}

		// Find what compressed blocks this read straddles.
		const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();
		const uint64 CompressionBlockSize = TocResource.Header.CompressionBlockSize;
		int32 FirstBlockIndex = int32(ResolvedOffset / CompressionBlockSize);
		int32 LastBlockIndex = int32((Align(ResolvedOffset + ResolvedSize, CompressionBlockSize) - 1) / CompressionBlockSize);

		// Determine size of the result and set up output buffers
		uint64 TotalCompressedSize = 0;
		uint64 TotalAlignedSize = 0;
		for (int32 BlockIndex = FirstBlockIndex; BlockIndex <= LastBlockIndex; ++BlockIndex)
		{
			const FIoStoreTocCompressedBlockEntry& CompressionBlock = TocResource.CompressionBlocks[BlockIndex];
			TotalCompressedSize += CompressionBlock.GetCompressedSize();
			TotalAlignedSize += Align(CompressionBlock.GetCompressedSize(), FAES::AESBlockSize);
		}

		FIoStoreCompressedReadResult Result;
		Result.IoBuffer = FIoBuffer(TotalAlignedSize);
		Result.Blocks.Reserve(LastBlockIndex + 1 - FirstBlockIndex);
		Result.UncompressedOffset = ResolvedOffset % CompressionBlockSize;
		Result.UncompressedSize = ResolvedSize;
		Result.TotalCompressedSize = TotalCompressedSize;

		// Set up the result blocks.
		uint64 CurrentOffset = 0;
		for (int32 BlockIndex = FirstBlockIndex; BlockIndex <= LastBlockIndex; ++BlockIndex)
		{
			const FIoStoreTocCompressedBlockEntry& CompressionBlock = TocResource.CompressionBlocks[BlockIndex];
			FIoStoreCompressedBlockInfo& BlockInfo = Result.Blocks.AddDefaulted_GetRef();
			
			BlockInfo.CompressionMethod = TocResource.CompressionMethods[CompressionBlock.GetCompressionMethodIndex()];
			BlockInfo.CompressedSize = CompressionBlock.GetCompressedSize();
			BlockInfo.UncompressedSize = CompressionBlock.GetUncompressedSize();
			BlockInfo.OffsetInBuffer = CurrentOffset;
			BlockInfo.AlignedSize = Align(CompressionBlock.GetCompressedSize(), FAES::AESBlockSize);
			CurrentOffset += BlockInfo.AlignedSize;
		}

		uint8* OutputBuffer = Result.IoBuffer.Data();

		// We can read the entire thing at once since we obligate the caller to skip the alignment padding.
		{
			const FIoStoreTocCompressedBlockEntry& CompressionBlock = TocResource.CompressionBlocks[FirstBlockIndex];
			int32 PartitionIndex = int32(CompressionBlock.GetOffset() / TocResource.Header.PartitionSize);
			int64 PartitionOffset = int64(CompressionBlock.GetOffset() % TocResource.Header.PartitionSize);

			std::atomic_bool bReadSucceeded;
			UE::Tasks::FTask ReadTask = StartAsyncRead(PartitionIndex, PartitionOffset, TotalAlignedSize, OutputBuffer, &bReadSucceeded);

			{
				TRACE_CPUPROFILER_EVENT_SCOPE(WaitForIo);
				ReadTask.Wait();
			}

			if (bReadSucceeded == false)
			{
				UE_LOGF(LogIoStore, Error, "Read from container %ls failed (partition %d, offset %" INT64_FMT ", size %" UINT64_FMT ")", *ContainerPath, PartitionIndex, PartitionOffset, TotalAlignedSize);
				return FIoStoreCompressedReadResult();
			}
		}

		if (bDecrypt && EnumHasAnyFlags(TocResource.Header.ContainerFlags, EIoContainerFlags::Encrypted) )
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Decrypt);

			for (int32 BlockIndex = FirstBlockIndex; BlockIndex <= LastBlockIndex; ++BlockIndex)
			{
				FIoStoreCompressedBlockInfo& OutputBlock = Result.Blocks[BlockIndex - FirstBlockIndex];
				uint8* Buffer = OutputBuffer + OutputBlock.OffsetInBuffer;
				DecryptBlock(Buffer, OutputBlock.AlignedSize, BlockIndex);
			}
		}
		return Result;
	}

	const FIoDirectoryIndexReader& GetDirectoryIndexReader() const
	{
		return TocReader.GetDirectoryIndexReader();
	}

	bool TocChunkContainsBlockIndex(const int32 TocEntryIndex, const int32 BlockIndex) const
	{
		const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();
		const FIoOffsetAndLength& OffsetLength = TocResource.ChunkOffsetLengths[TocEntryIndex];

		const uint64 CompressionBlockSize = TocResource.Header.CompressionBlockSize;
		int32 FirstBlockIndex = int32(OffsetLength.GetOffset() / CompressionBlockSize);
		int32 LastBlockIndex = int32((Align(OffsetLength.GetOffset() + OffsetLength.GetLength(), CompressionBlockSize) - 1) / CompressionBlockSize);

		return BlockIndex >= FirstBlockIndex && BlockIndex <= LastBlockIndex;
	}

	uint64 GetPartitionSize() const
	{
		return TocReader.GetTocResource().Header.PartitionSize;
	}

	uint32 GetCompressionBlockSize() const
	{
		return TocReader.GetTocResource().Header.CompressionBlockSize;
	}
	
	const TArray<FName>& GetCompressionMethods() const
	{
		return TocReader.GetTocResource().CompressionMethods;
	}

	bool EnumerateCompressedBlocksForChunk(const FIoChunkId& ChunkId, TFunction<bool(const FIoStoreTocCompressedBlockInfo&)>&& Callback) const
	{
		const FIoOffsetAndLength* OffsetAndLength = TocReader.GetOffsetAndLength(ChunkId);
		if (!OffsetAndLength)
		{
			return false;
		}

		// Find what compressed blocks this chunk straddles.
		const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();
		const uint64 CompressionBlockSize = TocResource.Header.CompressionBlockSize;
		int32 FirstBlockIndex = int32(OffsetAndLength->GetOffset() / CompressionBlockSize);
		int32 LastBlockIndex = int32((Align(OffsetAndLength->GetOffset() + OffsetAndLength->GetLength(), CompressionBlockSize) - 1) / CompressionBlockSize);

		for (int32 BlockIndex = FirstBlockIndex; BlockIndex <= LastBlockIndex; ++BlockIndex)
		{
			const FIoStoreTocCompressedBlockEntry& Entry = TocResource.CompressionBlocks[BlockIndex];
			FIoStoreTocCompressedBlockInfo Info
			{
				Entry.GetOffset(),
				Entry.GetCompressedSize(),
				Entry.GetUncompressedSize(),
				Entry.GetCompressionMethodIndex()
			};
			if (!Callback(Info))
			{
				break;
			}
		}
		return true;
	}

	void EnumerateCompressedBlocks(TFunction<bool(const FIoStoreTocCompressedBlockInfo&)>&& Callback) const
	{
		const FIoStoreTocResourceView& TocResource = TocReader.GetTocResource();

		for (int32 BlockIndex = 0; BlockIndex < TocResource.CompressionBlocks.Num(); ++BlockIndex)
		{
			const FIoStoreTocCompressedBlockEntry& Entry = TocResource.CompressionBlocks[BlockIndex];
			FIoStoreTocCompressedBlockInfo Info
			{
				Entry.GetOffset(),
				Entry.GetCompressedSize(),
				Entry.GetUncompressedSize(),
				Entry.GetCompressionMethodIndex()
			};
			if (!Callback(Info))
			{
				break;
			}
		}
	}

	void GetContainerFilePaths(TArray<FString>& OutPaths)
	{
		TStringBuilder<256> Sb;

		for (uint32 PartitionIndex = 0; PartitionIndex < TocReader.GetTocResource().Header.PartitionCount; ++PartitionIndex)
		{
			Sb.Reset();
			Sb.Append(ContainerPath);
			if (PartitionIndex > 0)
			{
				Sb.Append(FString::Printf(TEXT("_s%d"), PartitionIndex));
			}
			Sb.Append(TEXT(".ucas"));
			OutPaths.Emplace(Sb);
		}
	}

private:


	/**
	 * Decrypts one compression block in place
	 */
	void DecryptBlock(uint8* Data, uint64 Size, int32 BlockIndex) const
	{
		const FIoStoreTocResourceView& Toc = TocReader.GetTocResource();

		if (Toc.Header.EncryptionMethod == EIoEncryptionMethod::AES_CTR)
		{
			uint8 CounterBlock[FIoStoreEncryptionIV::CounterBlockSizeInBytes];

			Toc.GetBlockIV(BlockIndex).ToCounterBlock(CounterBlock);

			UE::Crypto::FAES_CTR::Decrypt(TArrayView64<uint8>(Data, static_cast<int64>(Size)), TocReader.GetDecryptionKey(),
				TConstArrayView64<uint8>(CounterBlock, UE_ARRAY_COUNT(CounterBlock)));
		}
		else
		{
			FAES::DecryptData(Data, Size, TocReader.GetDecryptionKey());
		}
	}

	FIoStoreTocReader TocReader;
	TArray<TUniquePtr<FContainerFileAccess>> ContainerFileAccessors;
	FString ContainerPath;
};

FIoStoreReader::FIoStoreReader()
	: Impl(new FIoStoreReaderImpl())
{
}

FIoStoreReader::~FIoStoreReader()
{
	delete Impl;
}

FIoStatus FIoStoreReader::Initialize(FStringView InContainerPath, const TMap<FGuid, FAES::FAESKey>& InDecryptionKeys)
{
	return Impl->Initialize(InContainerPath, InDecryptionKeys);
}

FIoContainerId FIoStoreReader::GetContainerId() const
{
	return Impl->GetContainerId();
}

uint32 FIoStoreReader::GetVersion() const
{
	return Impl->GetVersion();
}

EIoContainerFlags FIoStoreReader::GetContainerFlags() const
{
	return Impl->GetContainerFlags();
}

FGuid FIoStoreReader::GetEncryptionKeyGuid() const
{
	return Impl->GetEncryptionKeyGuid();
}

EIoEncryptionMethod FIoStoreReader::GetEncryptionMethod() const
{
	return Impl->GetEncryptionMethod();
}

int32 FIoStoreReader::GetChunkCount() const
{
	return Impl->GetChunkCount();
}

FString FIoStoreReader::GetContainerName() const
{
	return Impl->GetContainerName();
}

void FIoStoreReader::EnumerateChunks(TFunction<bool(FIoStoreTocChunkInfo&&)>&& Callback) const
{
	Impl->EnumerateChunks(MoveTemp(Callback));
}

TIoStatusOr<FIoStoreTocChunkInfo> FIoStoreReader::GetChunkInfo(const FIoChunkId& Chunk) const
{
	return Impl->GetChunkInfo(Chunk);
}

TIoStatusOr<FIoStoreTocChunkInfo> FIoStoreReader::GetChunkInfo(const uint32 TocEntryIndex) const
{
	return Impl->GetChunkInfo(TocEntryIndex);
}

TIoStatusOr<FIoBuffer> FIoStoreReader::Read(const FIoChunkId& Chunk, const FIoReadOptions& Options) const
{
	return Impl->Read(Chunk, Options);
}

TIoStatusOr<FIoStoreCompressedReadResult> FIoStoreReader::ReadCompressed(const FIoChunkId& Chunk, const FIoReadOptions& Options, bool bDecrypt) const
{
	return Impl->ReadCompressed(Chunk, Options, bDecrypt);
}

UE::Tasks::TTask<TIoStatusOr<FIoBuffer>> FIoStoreReader::ReadAsync(const FIoChunkId& Chunk, const FIoReadOptions& Options) const
{
	return Impl->ReadAsync(Chunk, Options);
}

const FIoDirectoryIndexReader& FIoStoreReader::GetDirectoryIndexReader() const
{
	return Impl->GetDirectoryIndexReader();
}

uint64 FIoStoreReader::GetPartitionSize() const
{
	return Impl->GetPartitionSize();
}

uint32 FIoStoreReader::GetCompressionBlockSize() const
{
	return Impl->GetCompressionBlockSize();
}

const TArray<FName>& FIoStoreReader::GetCompressionMethods() const
{
	return Impl->GetCompressionMethods();
}

void FIoStoreReader::EnumerateCompressedBlocks(TFunction<bool(const FIoStoreTocCompressedBlockInfo&)>&& Callback) const
{
	Impl->EnumerateCompressedBlocks(MoveTemp(Callback));
}

void FIoStoreReader::EnumerateCompressedBlocksForChunk(const FIoChunkId& Chunk, TFunction<bool(const FIoStoreTocCompressedBlockInfo&)>&& Callback) const
{
	Impl->EnumerateCompressedBlocksForChunk(Chunk, MoveTemp(Callback));
}

void FIoStoreReader::GetContainerFilePaths(TArray<FString>& OutPaths)
{
	Impl->GetContainerFilePaths(OutPaths);
}

static TAutoConsoleVariable<bool> CVarIoStoreAllowMemoryMappedUtoc(
	TEXT("IoStore.AllowMemoryMappedUtoc"),
	true,
	TEXT("Allow IoStore to memory map utoc containers instead of loading thier content as a whole into memory.")
	);

FIoStoreTocResourceStorage::FIoStoreTocResourceStorage(const TCHAR* TocFilePath)
{
	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();

	// try memory mapping first
	if (FPlatformProperties::SupportsMemoryMappedFiles() && CVarIoStoreAllowMemoryMappedUtoc.GetValueOnAnyThread())
	{
		FOpenMappedResult Result = Ipf.OpenMappedEx(TocFilePath, IPlatformFile::EOpenReadFlags::None);
		if (Result.HasValue())
		{
			FMappedFile Mapped;
			Mapped.MappedFile = Result.StealValue();
			Data.Emplace<FMappedFile>(MoveTemp(Mapped));
		}
	}
	// then try to open file directly and own all read blocks.
	if (Data.IsType<FEmptyVariantState>())
	{
		FFileOpenResult Result = Ipf.OpenRead(TocFilePath, IPlatformFile::EOpenReadFlags::None);
		if (Result.HasValue())
		{
			FReadBlocks Blocks;
			Blocks.File = Result.StealValue();
			Data.Emplace<FReadBlocks>(MoveTemp(Blocks));
		}
	}
}

uint64 FIoStoreTocResourceStorage::GetAllocatedSize() const
{
	auto Visitor = [](auto&& V) -> int64
	{
		using ValueType = std::decay_t<decltype(V)>;
		if constexpr (std::is_same_v<ValueType, FReadBlocks>)
		{
			return V.Blocks.GetAllocatedSize();
		}
		else if constexpr (std::is_same_v<ValueType, FMappedFile>)
		{
			return sizeof(*V.MappedFile) + V.MappedRegions.GetAllocatedSize() + V.OwnedRegions.GetAllocatedSize();
		}
		else
		{
			return 0ll;
		}
	};
	return sizeof(*this) + Visit(Visitor, Data);
}

TConstArrayView<uint8> FIoStoreTocResourceStorage::ChopBytes(FReadBlocks& Blocks, int32 Size)
{
	if (Size <= 0)
	{
		return TConstArrayView<uint8>();
	}
	auto& Range = Blocks.Blocks.AddDefaulted_GetRef();
	Range.SetNumUninitialized(Size);
	if (Blocks.File->Read(Range.GetData(), Size))
	{
		return MakeConstArrayView(Range);
	}
	Blocks.Blocks.Pop();
	Blocks.File->SeekFromEnd();
	return TConstArrayView<uint8>();
}

TConstArrayView<uint8> FIoStoreTocResourceStorage::ChopBytes(FMappedFile& MappedFile, int32 Size)
{
	if (Size <= 0)
	{
		return TConstArrayView<uint8>();
	}
	TUniquePtr<IMappedFileRegion> Region(MappedFile.MappedFile->MapRegion(MappedFile.Cursor, Size));
	const int32 ActualSize = static_cast<int32>(Region->GetMappedSize());
	ensureAlways(ActualSize == Size);
	// optimization for small regions
	if (ActualSize < FPlatformMemory::GetConstants().OsAllocationGranularity)
	{
		auto& Range = MappedFile.OwnedRegions.Emplace_GetRef(Region->GetMappedPtr(), ActualSize);
		Region.Reset(); // intentionally drop mapped Region to let the OS to unload the page
		MappedFile.Cursor += ActualSize;
		MappedFile.bLastReadBlockWasOwned = true;
		return MakeConstArrayView(Range);
	}
	else
	{
		auto& Range = MappedFile.MappedRegions.Add_GetRef(MoveTemp(Region));
		MappedFile.Cursor += ActualSize;
		MappedFile.bLastReadBlockWasOwned = false;
		return TConstArrayView<uint8>(Range->GetMappedPtr(), ActualSize);
	}
}

void FIoStoreTocResourceStorage::ReleaseOwnershipOfLastBlock()
{
	auto Visitor = [](auto&& V)
	{
		using ValueType = std::decay_t<decltype(V)>;
		auto NoShrink = EAllowShrinking::No;
		if constexpr (std::is_same_v<ValueType, FReadBlocks>)
		{
			V.Blocks.Pop(NoShrink);
		}
		else if constexpr (std::is_same_v<ValueType, FMappedFile>)
		{
			if (V.bLastReadBlockWasOwned)
			{
				V.OwnedRegions.Pop(NoShrink);
			}
			else
			{
				V.MappedRegions.Pop(NoShrink);
			}
		}
	};
	Visit(Visitor, Data);
}

void FIoStoreTocResourceStorage::FinalizeRead()
{
	auto Visitor = [](auto&& V)
	{
		using ValueType = std::decay_t<decltype(V)>;
		if constexpr (std::is_same_v<ValueType, FReadBlocks>)
		{
			V.File.Reset();
		}
	};
	Visit(Visitor, Data);
}

bool FIoStoreTocResourceStorage::Skip(int32 Size)
{
	if (Size <= 0)
	{
		return true;
	}

	auto Visitor = [Size](auto&& V) -> bool
	{
		using ValueType = std::decay_t<decltype(V)>;

		if constexpr (std::is_same_v<ValueType, FReadBlocks>)
		{
			return V.File.IsValid() && V.File->Seek(V.File->Tell() + Size);
		}
		else if constexpr (std::is_same_v<ValueType, FMappedFile>)
		{
			V.Cursor += Size;
			return true;
		}
		else
		{
			return false;
		}
	};

	return Visit(Visitor, Data);
}

TArrayView<uint8> FIoStoreTocResourceStorage::AllocateOwned(int32 Size)
{
	if (Size <= 0)
	{
		return TArrayView<uint8>();
	}

	// Storage that was never backed by a file only holds owned blocks
	if (Data.IsType<FEmptyVariantState>())
	{
		Data.Emplace<FReadBlocks>();
	}

	auto Visitor = [Size](auto&& V) -> TArrayView<uint8>
	{
		using ValueType = std::decay_t<decltype(V)>;

		if constexpr (std::is_same_v<ValueType, FReadBlocks>)
		{
			auto& Block = V.Blocks.AddDefaulted_GetRef();

			Block.SetNumUninitialized(Size);

			return MakeArrayView(Block.GetData(), Block.Num());
		}
		else if constexpr (std::is_same_v<ValueType, FMappedFile>)
		{
			auto& Block = V.OwnedRegions.AddDefaulted_GetRef();

			Block.SetNumUninitialized(Size);

			return MakeArrayView(Block.GetData(), Block.Num());
		}
		else
		{
			return TArrayView<uint8>();
		}
	};

	return Visit(Visitor, Data);
}

namespace UE::IoStore::Private
{

/**
 * Checks the on-disk section sizes stored in the header (EIoStoreTocVersion::EncryptedTocSections and later) against the
 * entry counts. Encrypted sections are at least their plaintext size and padded to the AES block size, unencrypted
 * sections are exactly their plaintext size.
 */
static bool AreTocSectionSizesValid(const FIoStoreTocHeader& Header)
{
	const uint64 ChunkIdsPlainSize = uint64(Header.TocEntryCount) * sizeof(FIoChunkId);
	const uint64 ChunkMetaDataPlainSize = uint64(Header.TocEntryCount) * sizeof(FIoStoreTocEntryMeta);
	const uint64 SourceHashesPlainSize = uint64(Header.TocSourceHashCount) * sizeof(FIoStoreTocSourceHashEntry);

	if (!Header.HasEncryptedTocSections())
	{
		return Header.ChunkIdsSize == ChunkIdsPlainSize
			&& Header.ChunkMetaDataSize == ChunkMetaDataPlainSize
			&& Header.SourceHashesSize == SourceHashesPlainSize;
	}

	auto IsValidEncryptedSize = [](uint64 StoredSize, uint64 PlainSize)
	{
		return StoredSize >= PlainSize && StoredSize < PlainSize + FAES::AESBlockSize && IsAligned(StoredSize, FAES::AESBlockSize);
	};

	const bool bHasDirectoryIndex = EnumHasAnyFlags(Header.ContainerFlags, EIoContainerFlags::Indexed) && Header.DirectoryIndexSize > 0;

	return IsValidEncryptedSize(Header.ChunkIdsSize, ChunkIdsPlainSize)
		&& IsValidEncryptedSize(Header.ChunkMetaDataSize, ChunkMetaDataPlainSize)
		&& IsValidEncryptedSize(Header.SourceHashesSize, SourceHashesPlainSize)
		&& (!bHasDirectoryIndex || IsAligned(Header.DirectoryIndexSize, FAES::AESBlockSize));
}

/** Appends one part of an encryption unit, padded to the AES block size by repeating the part's own leading bytes. */
static void AppendTocSectionPadded(TArray<uint8>& Out, const void* Data, uint64 Size)
{
	if (Size == 0)
	{
		return;
	}

	const int64 PartStart = Out.Num();

	Out.Append(static_cast<const uint8*>(Data), IntCastChecked<int32>(Size));

	const int64 PartEnd = Out.Num();
	const int64 AlignedEnd = PartStart + int64(Align(Size, FAES::AESBlockSize));

	for (int64 FillIndex = PartEnd; FillIndex < AlignedEnd; ++FillIndex)
	{
		const uint8 FillByte = Out[IntCastChecked<int32>(PartStart + ((FillIndex - PartEnd) % int64(Size)))];

		Out.Add(FillByte);
	}
}

/** Encrypts one TOC encryption unit in place. Methods that store IVs get one derived from the key and the plaintext. */
static void EncryptTocSection(TArray<uint8>& Data, EIoEncryptionMethod Method, const FAES::FAESKey& Key, FIoStoreEncryptionIV& OutIV)
{
	OutIV = FIoStoreEncryptionIV();

	if (Data.IsEmpty())
	{
		return;
	}

	check(IsAligned(Data.Num(), FAES::AESBlockSize));

	if (EncryptionMethodNeedsStoredIVs(Method))
	{
		OutIV = FIoStoreEncryptionIV::FromKeyedContentHash(Key, Data.GetData(), Data.Num());
	}

	if (Method == EIoEncryptionMethod::AES_CTR)
	{

		uint8 CounterBlock[FIoStoreEncryptionIV::CounterBlockSizeInBytes];

		OutIV.ToCounterBlock(CounterBlock);

		UE::Crypto::FAES_CTR::Encrypt(TArrayView64<uint8>(Data.GetData(), Data.Num()), Key,
			TConstArrayView64<uint8>(CounterBlock, UE_ARRAY_COUNT(CounterBlock)));
	}
	else
	{
		FAES::EncryptData(Data.GetData(), Data.Num(), Key);
	}
}

/** Decrypts (part of) a TOC encryption unit in place. StartBlockIndex is the AES block offset of Data within its unit. */
static bool DecryptTocSection(TArrayView<uint8> Data, EIoEncryptionMethod Method, const FAES::FAESKey& Key, const FIoStoreEncryptionIV& IV, uint32 StartBlockIndex)
{
	if (Data.IsEmpty())
	{
		return true;
	}

	if (!IsAligned(Data.Num(), FAES::AESBlockSize))
	{
		return false;
	}

	if (Method == EIoEncryptionMethod::AES_CTR)
	{
		uint8 CounterBlock[FIoStoreEncryptionIV::CounterBlockSizeInBytes];

		IV.ToCounterBlock(CounterBlock, StartBlockIndex);

		UE::Crypto::FAES_CTR::Decrypt(TArrayView64<uint8>(Data.GetData(), Data.Num()), Key,
			TConstArrayView64<uint8>(CounterBlock, UE_ARRAY_COUNT(CounterBlock)));
	}
	else
	{
		FAES::DecryptData(Data.GetData(), Data.Num(), Key);
	}

	return true;
}

} // namespace UE::IoStore::Private

static FIoStatus ValidateTocHeader(FIoStoreTocHeader& Header, const TCHAR* TocFilePath)
{
	if (!Header.CheckMagic())
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("TOC header magic mismatch while reading '") << TocFilePath << TEXT("'");
	}

	if (Header.TocHeaderSize != sizeof(FIoStoreTocHeader))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("TOC header size mismatch while reading '") << TocFilePath << TEXT("'");
	}

	if (Header.TocCompressedBlockEntrySize != sizeof(FIoStoreTocCompressedBlockEntry))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("TOC compressed block entry size mismatch while reading '") << TocFilePath << TEXT("'");
	}

	if (Header.Version < static_cast<uint8>(EIoStoreTocVersion::DirectoryIndex))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Outdated TOC header version while reading '") << TocFilePath << TEXT("'");
	}

	if (Header.Version > static_cast<uint8>(EIoStoreTocVersion::Latest))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Too new TOC header version while reading '") << TocFilePath << TEXT("'");
	}

	if (Header.Version < static_cast<uint8>(EIoStoreTocVersion::ContainerEncryptionMethod))
	{
		Header.EncryptionMethod = EnumHasAnyFlags(Header.ContainerFlags, EIoContainerFlags::Encrypted) ? EIoEncryptionMethod::AES : EIoEncryptionMethod::None;
		Header.EncryptionIVCount = 0;
	}

	if (Header.Version < static_cast<uint8>(EIoStoreTocVersion::EncryptedTocSections))
	{
		Header.ChunkIdsSize = 0;
		Header.ChunkMetaDataSize = 0;
		Header.SourceHashesSize = 0;
	}
	else if (!UE::IoStore::Private::AreTocSectionSizesValid(Header))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("TOC section sizes don't match the entry counts while reading '") << TocFilePath << TEXT("'");
	}

	return FIoStatus::Ok;
}

static void FixupTocHeaderPartitions(FIoStoreTocHeader& Header)
{
	if (Header.Version < static_cast<uint8>(EIoStoreTocVersion::PartitionSize))
	{
		Header.PartitionCount = 1;
		Header.PartitionSize = MAX_uint64;
	}
}

FIoStatus FIoStoreTocResourceView::Read(const TCHAR* TocFilePath, EIoStoreTocReadOptions ReadOptions, FIoStoreTocResourceView& OutTocResource, FIoStoreTocResourceStorage& OutTocStorage)
{
	check(TocFilePath != nullptr);

	FIoStoreTocResourceStorage TocStorage(TocFilePath);

	if (!TocStorage.IsLoaded())
	{
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed) << TEXT("Failed to open IoStore TOC file '") << TocFilePath << TEXT("'");
	}

	// Header
	FIoStoreTocHeader& Header = OutTocResource.Header;
	if (TArray<FIoStoreTocHeader> HeaderView = TocStorage.ChopArray<FIoStoreTocHeader>(1); !HeaderView.IsEmpty())
	{
		FPlatformMemory::Memcpy(&Header, HeaderView.GetData(), HeaderView.NumBytes());
	}
	else
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Failed to read IoStore TOC file '") << TocFilePath << TEXT("'");
	}

	if (FIoStatus Status = ValidateTocHeader(Header, TocFilePath); !Status.IsOk())
	{
		return Status;
	}

	const bool bEncryptedTocSections = Header.HasEncryptedTocSections();
	const bool bTocSectionsLayout = Header.Version >= static_cast<uint8>(EIoStoreTocVersion::EncryptedTocSections);
	const bool bHasDirectoryIndex = EnumHasAnyFlags(Header.ContainerFlags, EIoContainerFlags::Indexed) && Header.DirectoryIndexSize > 0;

	// Chunk IDs
	if (bEncryptedTocSections)
	{
		OutTocResource.EncryptedChunkIds = TocStorage.ChopView<uint8>(IntCastChecked<int32>(Header.ChunkIdsSize));
	}
	else
	{
		OutTocResource.ChunkIds = TocStorage.ChopView<FIoChunkId>(Header.TocEntryCount);
	}

	// Chunk offsets
	OutTocResource.ChunkOffsetLengths = TocStorage.ChopView<FIoOffsetAndLength>(Header.TocEntryCount);

	// Chunk perfect hash map
	uint32 PerfectHashSeedsCount = 0;
	uint32 ChunksWithoutPerfectHashCount = 0;
	if (Header.Version >= static_cast<uint8>(EIoStoreTocVersion::PerfectHashWithOverflow))
	{
		PerfectHashSeedsCount = Header.TocChunkPerfectHashSeedsCount;
		ChunksWithoutPerfectHashCount = Header.TocChunksWithoutPerfectHashCount;
	}
	else if (Header.Version >= static_cast<uint8>(EIoStoreTocVersion::PerfectHash))
	{
		PerfectHashSeedsCount = Header.TocChunkPerfectHashSeedsCount;
	}
	if (PerfectHashSeedsCount)
	{
		OutTocResource.ChunkPerfectHashSeeds = TocStorage.ChopView<int32>(PerfectHashSeedsCount);
	}
	if (ChunksWithoutPerfectHashCount)
	{
		OutTocResource.ChunkIndicesWithoutPerfectHash = TocStorage.ChopView<int32>(ChunksWithoutPerfectHashCount);
	}

	// Compression blocks
	OutTocResource.CompressionBlocks = TocStorage.ChopView<FIoStoreTocCompressedBlockEntry>(Header.TocCompressedBlockEntryCount);

	// Encryption IVs
	{
		const uint64 DirectoryIndexIVCount = (!bTocSectionsLayout && EnumHasAnyFlags(Header.ContainerFlags, EIoContainerFlags::Indexed)) ? 1 : 0;
		const uint64 ExpectedIVCount = EncryptionMethodNeedsStoredIVs(Header.EncryptionMethod) ?
						uint64(Header.TocCompressedBlockEntryCount) + DirectoryIndexIVCount : 0;

		if (uint64(Header.EncryptionIVCount) != ExpectedIVCount)
		{
			return FIoStatus(EIoErrorCode::CorruptToc, FString::Printf(
				TEXT("TOC has %u encryption IVs but %s over %u compression blocks needs %" UINT64_FMT ", while reading '%s'"),
				Header.EncryptionIVCount, LexToString(Header.EncryptionMethod),
				Header.TocCompressedBlockEntryCount, ExpectedIVCount, TocFilePath));
		}

		if (Header.EncryptionIVCount > 0)
		{
			OutTocResource.EncryptionIVs = TocStorage.ChopView<FIoStoreEncryptionIV>(Header.EncryptionIVCount);
		}

		// TOC section IVs, directly after the compression block IVs
		if (const uint32 TocSectionIVCount = Header.GetTocSectionIVCount(); TocSectionIVCount > 0)
		{
			OutTocResource.TocSectionIVs = TocStorage.ChopView<FIoStoreEncryptionIV>(TocSectionIVCount);
		}
	}

	// Compression methods
	{
		OutTocResource.CompressionMethods.Reserve(Header.CompressionMethodNameCount + 1);
		OutTocResource.CompressionMethods.Add(NAME_None);
		TArray<ANSICHAR> AnsiCompressionMethodNamesBlock = TocStorage.ChopArray<ANSICHAR>(Header.CompressionMethodNameCount * Header.CompressionMethodNameLength);
		const ANSICHAR* AnsiCompressionMethodNames = reinterpret_cast<const ANSICHAR*>(AnsiCompressionMethodNamesBlock.GetData());
		for (uint32 CompressonNameIndex = 0; CompressonNameIndex < Header.CompressionMethodNameCount; CompressonNameIndex++)
		{
			const ANSICHAR* AnsiCompressionMethodName = AnsiCompressionMethodNames + CompressonNameIndex * Header.CompressionMethodNameLength;
			OutTocResource.CompressionMethods.Add(FName(AnsiCompressionMethodName));
		}
	}

	// Chunk block signatures
	const bool bIsSigned	= EnumHasAnyFlags(Header.ContainerFlags, EIoContainerFlags::Signed);
	const bool bIsPatch		= EnumHasAnyFlags(Header.ContainerFlags, EIoContainerFlags::Patch);
	if ((IsSigningEnabled() && !bIsPatch) || bIsSigned)
	{
		if (!bIsSigned)
		{
			return FIoStatus(EIoErrorCode::SignatureError, TEXT("Missing signature"));
		}

		const int32 HashSize = TocStorage.ChopArray<int32>(1)[0];

		TArray<uint8> BothSignatures;
		BothSignatures.Reserve(2 * HashSize);
		BothSignatures.Append(TocStorage.ChopArray<uint8>(HashSize));
		BothSignatures.Append(TocStorage.ChopArray<uint8>(HashSize));
		FSHA1::HashBuffer(BothSignatures.GetData(), BothSignatures.Num(), OutTocResource.SignatureHash.Hash);

		TArrayView<uint8> TocSignature = MakeArrayView(BothSignatures.GetData(), HashSize);
		TArrayView<uint8> BlockSignature = MakeArrayView(BothSignatures.GetData() + HashSize, HashSize);
		TArray<uint8> IVSignature;

		if (bEncryptedTocSections)
		{
			IVSignature = TocStorage.ChopArray<uint8>(HashSize);
		}

		OutTocResource.ChunkBlockSignatures = TocStorage.ChopView<FSHAHash>(Header.TocCompressedBlockEntryCount);

		if (IsSigningEnabled())
		{
			FIoStatus SignatureStatus = ValidateContainerSignature(
				GetPublicSigningKey(),
				Header,
				OutTocResource.ChunkBlockSignatures,
				TocSignature,
				BlockSignature);
			if (!SignatureStatus.IsOk())
			{
				return SignatureStatus;
			}

			if (bEncryptedTocSections)
			{
				FIoStatus IVSignatureStatus = ValidateContainerIVSignature(GetPublicSigningKey(), OutTocResource.EncryptionIVs, OutTocResource.TocSectionIVs, IVSignature);

				if (!IVSignatureStatus.IsOk())
				{
					return IVSignatureStatus;
				}
			}
		}
	}

	// Patch containers have patch flags for each TOC entry
	if (Header.Version >= static_cast<uint8>(EIoStoreTocVersion::TocPatchFlags) && bIsPatch)
	{
		OutTocResource.PatchFlags = TocStorage.ChopView<EIoStoreTocPatchFlags>(Header.TocEntryCount);
	}

	if (bIsPatch)
	{
		const bool bHasPatchFlags = OutTocResource.PatchFlags.Num() == static_cast<int32>(Header.TocEntryCount)
			&& (OutTocResource.PatchFlags.IsEmpty() || OutTocResource.PatchFlags.GetData() != nullptr);

		bool bHasOnlyDeletedChunks = Header.PartitionCount == 0 && bHasPatchFlags;
		if (bHasOnlyDeletedChunks)
		{
			for (const EIoStoreTocPatchFlags PatchFlags : OutTocResource.PatchFlags)
			{
				bHasOnlyDeletedChunks &= EnumHasAnyFlags(PatchFlags, EIoStoreTocPatchFlags::Deleted);
			}
		}

		if (!bHasOnlyDeletedChunks)
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Patch container '") << TocFilePath << TEXT("' contains chunk(s) that are not deleted");
		}

		if (FPlatformFileManager::Get().GetPlatformFile().FileExists(*FPaths::ChangeExtension(TocFilePath, TEXT(".ucas"))))
		{
			return FIoStatusBuilder(EIoErrorCode::SignatureError) << TEXT("Patch container '") << TocFilePath << TEXT("' must not have a container file (.ucas)");
		}
	}

	// Directory index
	if (bHasDirectoryIndex)
	{
		if (EnumHasAnyFlags(ReadOptions, EIoStoreTocReadOptions::ReadDirectoryIndex))
		{
			TConstArrayView<uint8>& Target = bEncryptedTocSections ? OutTocResource.EncryptedDirectoryIndex : OutTocResource.DirectoryIndexBuffer;
			Target = TocStorage.ChopView<uint8>(Header.DirectoryIndexSize);
		}
		else if (EnumHasAnyFlags(ReadOptions, EIoStoreTocReadOptions::ReadTocMeta) && !TocStorage.Skip(Header.DirectoryIndexSize))
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Failed to skip the directory index while reading '") << TocFilePath << TEXT("'");
		}
	}

	// Meta
	if (EnumHasAnyFlags(ReadOptions, EIoStoreTocReadOptions::ReadTocMeta))
	{
		if (bEncryptedTocSections)
		{
			OutTocResource.EncryptedToolingSections = TocStorage.ChopView<uint8>(IntCastChecked<int32>(
				uint64(Header.ChunkMetaDataSize) + uint64(Header.SourceHashesSize)));
		}
		else if (Header.Version >= static_cast<uint8>(EIoStoreTocVersion::ReplaceIoChunkHashWithIoHash))
		{
			OutTocResource.ChunkMetas = TocStorage.ChopView<FIoStoreTocEntryMeta>(Header.TocEntryCount);
		}
		else
		{
			struct FIoStoreTocEntryMetaOld
			{
				uint8 ChunkHash[32];
				FIoStoreTocEntryMetaFlags Flags;
			};
			TArray<FIoStoreTocEntryMetaOld> OldChunkMetas = TocStorage.ChopArray<FIoStoreTocEntryMetaOld>(Header.TocEntryCount);
			OutTocResource.LegacyChunkMetas.Reserve(OldChunkMetas.Num());
			for (const FIoStoreTocEntryMetaOld& OldChunkMeta : OldChunkMetas)
			{
				FIoStoreTocEntryMeta& ChunkMeta = OutTocResource.LegacyChunkMetas.Emplace_GetRef();
				FMemory::Memcpy(ChunkMeta.IoChunkHash.GetBytes(), &OldChunkMeta.ChunkHash, sizeof ChunkMeta.IoChunkHash);
				ChunkMeta.Flags = OldChunkMeta.Flags;
			}
			OutTocResource.ChunkMetas = MakeConstArrayView(OutTocResource.LegacyChunkMetas);
		}

		// Source hashes follow the meta table and are only read alongside it, otherwise the read
		// cursor would still be sitting at the start of the metas. When encrypted they are part of the tooling block above.
		if (!bEncryptedTocSections && Header.Version >= static_cast<uint8>(EIoStoreTocVersion::AddedSourceHashes) && Header.TocSourceHashCount > 0)
		{
			OutTocResource.SourceHashes = TocStorage.ChopView<FIoStoreTocSourceHashEntry>(Header.TocSourceHashCount);
		}
	}

	FixupTocHeaderPartitions(Header);

	TocStorage.FinalizeRead();
	OutTocStorage = MoveTemp(TocStorage);

	return FIoStatus::Ok;
}

FIoStatus FIoStoreTocResourceView::DecryptSections(const FAES::FAESKey& Key, FIoStoreTocResourceStorage& Storage)
{
	using namespace UE::IoStore::Private;

	if (bDecryptedSections || !EnumHasAnyFlags(Header.ContainerFlags, EIoContainerFlags::Encrypted))
	{
		return FIoStatus::Ok;
	}

	if (!Key.IsValid())
	{
		return FIoStatus(EIoErrorCode::InvalidEncryptionKey, TEXT("Missing key to decrypt the container TOC sections"));
	}

	// Copies a ciphertext section into storage owned memory and decrypts it there
	auto DecryptToOwned = [this, &Key, &Storage](TConstArrayView<uint8> Ciphertext, const FIoStoreEncryptionIV& IV, uint32 StartBlockIndex, TArrayView<uint8>& OutPlaintext) -> bool
	{
		OutPlaintext = Storage.AllocateOwned(Ciphertext.Num());

		if (OutPlaintext.Num() != Ciphertext.Num())
		{
			return false;
		}

		FMemory::Memcpy(OutPlaintext.GetData(), Ciphertext.GetData(), Ciphertext.Num());

		return DecryptTocSection(OutPlaintext, Header.EncryptionMethod, Key, IV, StartBlockIndex);
	};

	if (Header.HasEncryptedTocSections())
	{
		const uint32 TocSectionIVCount = Header.GetTocSectionIVCount();

		if (uint32(TocSectionIVs.Num()) != TocSectionIVCount)
		{
			return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Missing container TOC section IVs"));
		}

		const FIoStoreEncryptionIV RuntimeBlockIV = TocSectionIVCount > 0 ? TocSectionIVs[FIoStoreTocHeader::RuntimeBlockIVIdx] : FIoStoreEncryptionIV();
		const FIoStoreEncryptionIV ToolingBlockIV = TocSectionIVCount > 0 ? TocSectionIVs[FIoStoreTocHeader::ToolingBlockIVIdx] : FIoStoreEncryptionIV();

		if (!EncryptedChunkIds.IsEmpty())
		{
			TArrayView<uint8> Plaintext;

			if (uint32(EncryptedChunkIds.Num()) != Header.ChunkIdsSize || !DecryptToOwned(EncryptedChunkIds, RuntimeBlockIV, 0, Plaintext))
			{
				return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Failed to decrypt the container TOC chunk IDs"));
			}

			ChunkIds = TConstArrayView<FIoChunkId>(reinterpret_cast<const FIoChunkId*>(Plaintext.GetData()), Header.TocEntryCount);
		}

		if (!EncryptedDirectoryIndex.IsEmpty())
		{
			// The directory index follows the chunk IDs within the runtime block
			TArrayView<uint8> Plaintext;
			const uint32 StartBlockIndex = Header.ChunkIdsSize / FAES::AESBlockSize;

			if (uint32(EncryptedDirectoryIndex.Num()) != Header.DirectoryIndexSize || !DecryptToOwned(EncryptedDirectoryIndex, RuntimeBlockIV, StartBlockIndex, Plaintext))
			{
				return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Failed to decrypt the container TOC directory index"));
			}

			DirectoryIndexBuffer = Plaintext;
		}

		if (!EncryptedToolingSections.IsEmpty())
		{
			// Chunk meta data, then the source hashes, within the tooling block
			TArrayView<uint8> Plaintext;

			if (uint64(EncryptedToolingSections.Num()) != uint64(Header.ChunkMetaDataSize) + uint64(Header.SourceHashesSize) ||
				!DecryptToOwned(EncryptedToolingSections, ToolingBlockIV, 0, Plaintext))
			{
				return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Failed to decrypt the container TOC chunk meta data"));
			}

			ChunkMetas = TConstArrayView<FIoStoreTocEntryMeta>(reinterpret_cast<const FIoStoreTocEntryMeta*>(Plaintext.GetData()), Header.TocEntryCount);
			SourceHashes = TConstArrayView<FIoStoreTocSourceHashEntry>(
				reinterpret_cast<const FIoStoreTocSourceHashEntry*>(Plaintext.GetData() + Header.ChunkMetaDataSize), Header.TocSourceHashCount);
		}
	}
	else if (!DirectoryIndexBuffer.IsEmpty())
	{
		const bool bHasStoredIV = EncryptionMethodNeedsStoredIVs(Header.EncryptionMethod);

		if (bHasStoredIV && EncryptionIVs.IsEmpty())
		{
			return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Missing directory index IV"));
		}

		TArrayView<uint8> Plaintext;

		if (!DecryptToOwned(DirectoryIndexBuffer, bHasStoredIV ? GetDirectoryIndexIV() : FIoStoreEncryptionIV(), 0, Plaintext))
		{
			return FIoStatus(EIoErrorCode::CorruptToc, TEXT("Failed to decrypt the container TOC directory index"));
		}

		DirectoryIndexBuffer = Plaintext;
	}

	bDecryptedSections = true;

	return FIoStatus::Ok;
}

FIoStatus FIoStoreTocResource::DecryptSections(const FAES::FAESKey& Key)
{
	// Decrypt through a view, then take copies of the plaintext into the owning arrays
	FIoStoreTocResourceView View = AsView();
	FIoStoreTocResourceStorage Storage;

	FIoStatus Status = View.DecryptSections(Key, Storage);

	if (!Status.IsOk())
	{
		return Status;
	}

	if (View.ChunkIds.GetData() != ChunkIds.GetData())
	{
		ChunkIds = View.ChunkIds;
	}

	if (View.DirectoryIndexBuffer.GetData() != DirectoryIndexBuffer.GetData())
	{
		DirectoryIndexBuffer = View.DirectoryIndexBuffer;
	}

	if (View.ChunkMetas.GetData() != ChunkMetas.GetData())
	{
		ChunkMetas = View.ChunkMetas;
	}

	if (View.SourceHashes.GetData() != SourceHashes.GetData())
	{
		SourceHashes = View.SourceHashes;
	}

	bDecryptedSections = View.bDecryptedSections;

	return FIoStatus::Ok;
}

FIoStoreTocChunkInfo FIoStoreTocResource::GetTocChunkInfo(int32 TocEntryIndex) const
{
	return GetTocChunkInfoInternal(*this, TocEntryIndex);
}

FIoStoreTocResource FIoStoreTocResource::BuildResourceFromMappedView(const FIoStoreTocResourceView& View)
{
	FIoStoreTocResource Resource;
	Resource.Header = View.Header;
	Resource.ChunkIds = View.ChunkIds;
	Resource.ChunkOffsetLengths = View.ChunkOffsetLengths;
	Resource.ChunkPerfectHashSeeds = View.ChunkPerfectHashSeeds;
	Resource.ChunkIndicesWithoutPerfectHash = View.ChunkIndicesWithoutPerfectHash;
	Resource.CompressionBlocks = View.CompressionBlocks;
	Resource.EncryptionIVs = View.EncryptionIVs;
	Resource.TocSectionIVs = View.TocSectionIVs;

	Resource.CompressionMethods = View.CompressionMethods;
	Resource.SignatureHash = View.SignatureHash;
	Resource.ChunkBlockSignatures = View.ChunkBlockSignatures;
	Resource.DirectoryIndexBuffer = View.DirectoryIndexBuffer;
	Resource.ChunkMetas = View.ChunkMetas;
	Resource.SourceHashes = View.SourceHashes;
	Resource.PatchFlags = View.PatchFlags;
	Resource.EncryptedChunkIds = View.EncryptedChunkIds;
	Resource.EncryptedDirectoryIndex = View.EncryptedDirectoryIndex;
	Resource.EncryptedToolingSections = View.EncryptedToolingSections;
	Resource.bDecryptedSections = View.bDecryptedSections;

	return Resource;
}

FIoStatus FIoStoreTocResource::Read(const TCHAR* TocFilePath, EIoStoreTocReadOptions ReadOptions, FIoStoreTocResource& OutTocResource)
{
	FIoStoreTocResourceView View;
	FIoStoreTocResourceStorage Storage;
	FIoStatus Status = FIoStoreTocResourceView::Read(TocFilePath, ReadOptions, View, Storage);

	if (Status.IsOk())
	{
		OutTocResource = BuildResourceFromMappedView(View);
	}

	return Status;
}

static FString FormatLastErrorMessage(const TCHAR* PrefixMessage)
{
	TCHAR Buffer[256];
	uint32 LastError = FPlatformMisc::GetLastError();
	return FString::Printf(TEXT("%s Error: (%u: %s)."), PrefixMessage, LastError,
		FPlatformMisc::GetSystemErrorMessage(Buffer, UE_ARRAY_COUNT(Buffer), LastError));
}

TIoStatusOr<uint64> FIoStoreTocResource::Write(
	const TCHAR* TocFilePath,
	FIoStoreTocResource& TocResource,
	uint32 CompressionBlockSize,
	uint64 MaxPartitionSize,
	const FIoContainerSettings& ContainerSettings)
{
	using namespace UE::IoStore::Private;

	check(TocFilePath != nullptr);

	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> TocFileHandle(Ipf.OpenWrite(TocFilePath, /* append */ false, /* allowread */ true));

	if (!TocFileHandle)
	{
		FIoStatus Status = FIoStatusBuilder(EIoErrorCode::FileOpenFailed) << TEXT("Failed to open IoStore TOC file '") << TocFilePath << TEXT("'");
		return Status;
	}

	const FIoStoreTocHeader SourceHeader = TocResource.Header;
	const bool bSourceHeaderValid = SourceHeader.CheckMagic();

	const EIoEncryptionMethod EncryptionMethod = ContainerSettings.IsEncrypted() ? ContainerSettings.EncryptionMethod : EIoEncryptionMethod::None;
	const bool bEncryptTocSections = !EncryptionMethodExcludesStoredIVs(EncryptionMethod);
	const int32 EntryCount = TocResource.ChunkOffsetLengths.Num();

	// Encrypted TOC sections that were read and not decrypted, e.g. when re-signing, are written as is and need no key
	const bool bCanPassThrough = bEncryptTocSections
		&& bSourceHeaderValid
		&& !TocResource.bDecryptedSections
		&& SourceHeader.HasEncryptedTocSections()
		&& SourceHeader.EncryptionMethod == EncryptionMethod
		&& SourceHeader.EncryptionKeyGuid == ContainerSettings.EncryptionKeyGuid
		&& SourceHeader.TocEntryCount == uint32(EntryCount)
		&& uint32(TocResource.TocSectionIVs.Num()) == SourceHeader.GetTocSectionIVCount();
	const bool bPassThroughRuntimeBlock = bCanPassThrough && !TocResource.EncryptedChunkIds.IsEmpty();
	const bool bPassThroughToolingBlock = bCanPassThrough && !TocResource.EncryptedToolingSections.IsEmpty();

	if (bPassThroughRuntimeBlock)
	{
		if (uint32(TocResource.EncryptedChunkIds.Num()) != SourceHeader.ChunkIdsSize)
		{
			return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Size of the encrypted TOC chunk IDs doesn't match the TOC header"));
		}
	}
	else if (TocResource.ChunkIds.Num() != EntryCount)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Number of TOC chunk IDs doesn't match the number of offsets"));
	}

	if (bPassThroughToolingBlock)
	{
		if (uint64(TocResource.EncryptedToolingSections.Num()) != uint64(SourceHeader.ChunkMetaDataSize) + uint64(SourceHeader.SourceHashesSize))
		{
			return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Size of the encrypted TOC chunk meta data doesn't match the TOC header"));
		}
	}
	else if (TocResource.ChunkMetas.Num() != EntryCount)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Number of TOC chunk IDs doesn't match the number of chunk meta data"));
	}

	if (ContainerSettings.IsPatch() && !TocResource.PatchFlags.IsEmpty() && EntryCount != TocResource.PatchFlags.Num())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Number of TOC chunk IDs doesn't match the number of patch flags"));
	}

	if (!ContainerSettings.IsPatch() && !TocResource.PatchFlags.IsEmpty())
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Only patch containers can have patch flags"));
	}

	const bool bSourceDirectoryIndexIsCiphertext = bSourceHeaderValid
		&& !TocResource.bDecryptedSections
		&& EnumHasAnyFlags(SourceHeader.ContainerFlags, EIoContainerFlags::Encrypted)
		&& EncryptionMethodExcludesStoredIVs(SourceHeader.EncryptionMethod)
		&& SourceHeader.EncryptionMethod == EncryptionMethod
		&& SourceHeader.EncryptionKeyGuid == ContainerSettings.EncryptionKeyGuid;

	if (bSourceHeaderValid && EnumHasAnyFlags(SourceHeader.ContainerFlags, EIoContainerFlags::Encrypted) && !TocResource.bDecryptedSections
		&& !TocResource.DirectoryIndexBuffer.IsEmpty() && !bSourceDirectoryIndexIsCiphertext)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Encrypted directory index must be decrypted (DecryptSections) before writing"));
	}

	const int32 ExpectedIVCount = EncryptionMethodNeedsStoredIVs(EncryptionMethod) ? TocResource.CompressionBlocks.Num() : 0;
	const bool bHasLegacyDirectoryIndexIV = ExpectedIVCount > 0 && ContainerSettings.IsIndexed() && TocResource.EncryptionIVs.Num() == ExpectedIVCount + 1;

	if (TocResource.EncryptionIVs.Num() != ExpectedIVCount && !bHasLegacyDirectoryIndexIV)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, FString::Printf(
			TEXT("TOC has %d encryption IVs but %s over %d compression blocks needs %d (one per block)"),
			TocResource.EncryptionIVs.Num(), LexToString(EncryptionMethod),
			TocResource.CompressionBlocks.Num(), ExpectedIVCount));
	}

	const TConstArrayView<FIoStoreEncryptionIV> BlockIVs = MakeConstArrayView(TocResource.EncryptionIVs).Left(ExpectedIVCount);

	// Readers find a source hash by binary searching on chunk ID and only look when the chunk is
	// flagged as having one, so both of those have to hold before the container is written.
	if (!bPassThroughToolingBlock && !Algo::IsSortedBy(TocResource.SourceHashes, &FIoStoreTocSourceHashEntry::ChunkId))
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("TOC source hashes aren't sorted by chunk ID"));
	}

	if (!bPassThroughToolingBlock)
	{
		int32 FlaggedSourceHashCount = 0;

		for (const FIoStoreTocEntryMeta& ChunkMeta : TocResource.ChunkMetas)
		{
			if (EnumHasAnyFlags(ChunkMeta.Flags, FIoStoreTocEntryMetaFlags::HasSourceHash))
			{
				++FlaggedSourceHashCount;
			}
		}

		if (FlaggedSourceHashCount != TocResource.SourceHashes.Num())
		{
			return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Number of chunks flagged as having a source hash doesn't match the number of TOC source hashes"));
		}
	}

	bool bHasExplicitCompressionMethodNone = false;
	for (int32 CompressionMethodIndex = 0; CompressionMethodIndex < TocResource.CompressionMethods.Num(); ++CompressionMethodIndex)
	{
		if (TocResource.CompressionMethods[CompressionMethodIndex].IsNone())
		{
			if (CompressionMethodIndex != 0)
			{
				return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Compression method None must be the first compression method"));
			}
			bHasExplicitCompressionMethodNone = true;
		}
	}

	// Build the encrypted runtime block (chunk IDs + directory index) and tooling block (chunk meta data + source hashes)
	const bool bWriteDirectoryIndex = ContainerSettings.IsIndexed();
	uint32 DirectoryIndexSize = bWriteDirectoryIndex ? TocResource.DirectoryIndexBuffer.Num() : 0;
	uint32 SourceHashCount = TocResource.SourceHashes.Num();

	// On-disk section sizes, stored in the header. Unencrypted sections are their plaintext size.
	uint32 ChunkIdsSize = IntCastChecked<uint32>(uint64(EntryCount) * sizeof(FIoChunkId));
	uint32 ChunkMetaDataSize = IntCastChecked<uint32>(uint64(EntryCount) * sizeof(FIoStoreTocEntryMeta));
	uint32 SourceHashesSize = IntCastChecked<uint32>(uint64(SourceHashCount) * sizeof(FIoStoreTocSourceHashEntry));

	TArray<uint8> RuntimeBlock;
	TArray<uint8> ToolingBlock;
	FIoStoreEncryptionIV RuntimeBlockIV;
	FIoStoreEncryptionIV ToolingBlockIV;

	if (bEncryptTocSections)
	{
		const FAES::FAESKey& EncryptionKey = ContainerSettings.EncryptionKey;

		if (bPassThroughRuntimeBlock)
		{
			const bool bSourceHasDirectoryIndex = EnumHasAnyFlags(SourceHeader.ContainerFlags, EIoContainerFlags::Indexed) && SourceHeader.DirectoryIndexSize > 0;

			if (bWriteDirectoryIndex && bSourceHasDirectoryIndex && uint32(TocResource.EncryptedDirectoryIndex.Num()) != SourceHeader.DirectoryIndexSize)
			{
				return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Encrypted directory index missing, read the TOC with EIoStoreTocReadOptions::ReadDirectoryIndex"));
			}

			RuntimeBlock.Append(TocResource.EncryptedChunkIds);

			if (bWriteDirectoryIndex)
			{
				RuntimeBlock.Append(TocResource.EncryptedDirectoryIndex);
			}

			ChunkIdsSize = SourceHeader.ChunkIdsSize;
			DirectoryIndexSize = bWriteDirectoryIndex ? TocResource.EncryptedDirectoryIndex.Num() : 0;

			if (!TocResource.TocSectionIVs.IsEmpty())
			{
				RuntimeBlockIV = TocResource.TocSectionIVs[FIoStoreTocHeader::RuntimeBlockIVIdx];
			}
		}
		else
		{
			AppendTocSectionPadded(RuntimeBlock, TocResource.ChunkIds.GetData(), TocResource.ChunkIds.NumBytes());
			ChunkIdsSize = RuntimeBlock.Num();

			if (bWriteDirectoryIndex)
			{
				AppendTocSectionPadded(RuntimeBlock, TocResource.DirectoryIndexBuffer.GetData(), TocResource.DirectoryIndexBuffer.Num());
				DirectoryIndexSize = RuntimeBlock.Num() - ChunkIdsSize;
			}

			if (!RuntimeBlock.IsEmpty() && !EncryptionKey.IsValid())
			{
				return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Encrypting the TOC chunk IDs requires the container encryption key"));
			}

			EncryptTocSection(RuntimeBlock, EncryptionMethod, EncryptionKey, RuntimeBlockIV);
		}

		if (bPassThroughToolingBlock)
		{
			ToolingBlock.Append(TocResource.EncryptedToolingSections);
			SourceHashCount = SourceHeader.TocSourceHashCount;
			ChunkMetaDataSize = SourceHeader.ChunkMetaDataSize;
			SourceHashesSize = SourceHeader.SourceHashesSize;

			if (!TocResource.TocSectionIVs.IsEmpty())
			{
				ToolingBlockIV = TocResource.TocSectionIVs[FIoStoreTocHeader::ToolingBlockIVIdx];
			}
		}
		else
		{
			AppendTocSectionPadded(ToolingBlock, TocResource.ChunkMetas.GetData(), TocResource.ChunkMetas.NumBytes());
			ChunkMetaDataSize = ToolingBlock.Num();
			AppendTocSectionPadded(ToolingBlock, TocResource.SourceHashes.GetData(), TocResource.SourceHashes.NumBytes());
			SourceHashesSize = ToolingBlock.Num() - ChunkMetaDataSize;

			if (!ToolingBlock.IsEmpty() && !EncryptionKey.IsValid())
			{
				return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Encrypting the TOC chunk meta data requires the container encryption key"));
			}

			EncryptTocSection(ToolingBlock, EncryptionMethod, EncryptionKey, ToolingBlockIV);
		}
	}

	TArray<uint8> DirectoryIndexToWrite;
	const bool bEncryptDirectoryIndexOnly = ContainerSettings.IsEncrypted() && EncryptionMethodExcludesStoredIVs(EncryptionMethod)
		&& bWriteDirectoryIndex && !TocResource.DirectoryIndexBuffer.IsEmpty();

	if (bEncryptDirectoryIndexOnly)
	{
		if (bSourceDirectoryIndexIsCiphertext)
		{
			DirectoryIndexToWrite.Append(TocResource.DirectoryIndexBuffer);
		}
		else
		{
			if (!ContainerSettings.EncryptionKey.IsValid())
			{
				return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Encrypting the TOC directory index requires the container encryption key"));
			}

			FIoStoreEncryptionIV UnusedIV;
			AppendTocSectionPadded(DirectoryIndexToWrite, TocResource.DirectoryIndexBuffer.GetData(), TocResource.DirectoryIndexBuffer.Num());
			EncryptTocSection(DirectoryIndexToWrite, EncryptionMethod, ContainerSettings.EncryptionKey, UnusedIV);
		}

		DirectoryIndexSize = DirectoryIndexToWrite.Num();
	}

	// TOC section IVs, written directly after the compression block IVs, for methods that store IVs
	TArray<FIoStoreEncryptionIV, TFixedAllocator<FIoStoreTocHeader::EncryptedTocSectionIVCount>> TocSectionIVsToWrite;
	if (bEncryptTocSections && EncryptionMethodNeedsStoredIVs(EncryptionMethod))
	{
		TocSectionIVsToWrite.SetNum(FIoStoreTocHeader::EncryptedTocSectionIVCount);
		TocSectionIVsToWrite[FIoStoreTocHeader::RuntimeBlockIVIdx] = RuntimeBlockIV;
		TocSectionIVsToWrite[FIoStoreTocHeader::ToolingBlockIVIdx] = ToolingBlockIV;
	}

	FMemory::Memzero(&TocResource.Header, sizeof(FIoStoreTocHeader));

	FIoStoreTocHeader& TocHeader = TocResource.Header;
	TocHeader.MakeMagic();
	TocHeader.Version = static_cast<uint8>(EIoStoreTocVersion::Latest);
	TocHeader.TocHeaderSize = sizeof(TocHeader);
	TocHeader.TocEntryCount = EntryCount;
	TocHeader.TocChunkPerfectHashSeedsCount = TocResource.ChunkPerfectHashSeeds.Num();
	TocHeader.TocChunksWithoutPerfectHashCount = TocResource.ChunkIndicesWithoutPerfectHash.Num();
	TocHeader.TocSourceHashCount = SourceHashCount;
	TocHeader.TocCompressedBlockEntryCount = TocResource.CompressionBlocks.Num();
	TocHeader.TocCompressedBlockEntrySize = sizeof(FIoStoreTocCompressedBlockEntry);
	TocHeader.CompressionBlockSize = CompressionBlockSize;
	TocHeader.CompressionMethodNameCount = TocResource.CompressionMethods.Num() - (bHasExplicitCompressionMethodNone ? 1 : 0);
	TocHeader.CompressionMethodNameLength = FIoStoreTocResource::CompressionMethodNameLen;
	TocHeader.DirectoryIndexSize = DirectoryIndexSize;
	TocHeader.ContainerId = ContainerSettings.ContainerId;
	TocHeader.EncryptionKeyGuid = ContainerSettings.EncryptionKeyGuid;
	TocHeader.ContainerFlags = ContainerSettings.ContainerFlags;
	TocHeader.EncryptionMethod = EncryptionMethod;
	TocHeader.EncryptionIVCount = BlockIVs.Num();
	TocHeader.ChunkIdsSize = ChunkIdsSize;
	TocHeader.ChunkMetaDataSize = ChunkMetaDataSize;
	TocHeader.SourceHashesSize = SourceHashesSize;

	check(uint32(TocSectionIVsToWrite.Num()) == TocHeader.GetTocSectionIVCount());

	if (TocHeader.TocEntryCount == 0 || (EnumHasAnyFlags(TocHeader.ContainerFlags, EIoContainerFlags::Patch) && TocResource.CompressionBlocks.IsEmpty()))
	{
		TocHeader.PartitionCount = 0;
		TocHeader.PartitionSize = MAX_uint64;
	}
	else if (MaxPartitionSize)
	{
		const FIoStoreTocCompressedBlockEntry& LastBlock = TocResource.CompressionBlocks.Last();
		uint64 LastBlockEnd = LastBlock.GetOffset() + LastBlock.GetCompressedSize() - 1;
		TocHeader.PartitionCount = IntCastChecked<uint32>(LastBlockEnd / MaxPartitionSize + 1);
		check(TocHeader.PartitionCount > 0);
		TocHeader.PartitionSize = MaxPartitionSize;
	}
	else
	{
		TocHeader.PartitionCount = 1;
		TocHeader.PartitionSize = MAX_uint64;
	}

	TocFileHandle->Seek(0);

	// Header
	if (!TocFileHandle->Write(reinterpret_cast<const uint8*>(&TocResource.Header), sizeof(FIoStoreTocHeader)))
	{
		return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write TOC header.")));
	}

	// Chunk IDs
	const TConstArrayView<uint8> RuntimeBlockView = RuntimeBlock;

	const bool bChunkIdsWritten = bEncryptTocSections
		? WriteArray(TocFileHandle.Get(), RuntimeBlockView.Left(ChunkIdsSize))
		: WriteArray(TocFileHandle.Get(), TocResource.ChunkIds);

	if (!bChunkIdsWritten)
	{
		return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write chunk ids.")));
	}

	// Chunk offsets
	if (!WriteArray(TocFileHandle.Get(), TocResource.ChunkOffsetLengths))
	{
		return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write chunk offsets.")));
	}

	// Chunk perfect hash map
	if (!WriteArray(TocFileHandle.Get(), TocResource.ChunkPerfectHashSeeds))
	{
		return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write chunk hash seeds.")));
	}
	if (!WriteArray(TocFileHandle.Get(), TocResource.ChunkIndicesWithoutPerfectHash))
	{
		return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write chunk indices without perfect hash.")));
	}

	// Compression blocks
	if (!WriteArray(TocFileHandle.Get(), TocResource.CompressionBlocks))
	{
		return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write chunk block entries.")));
	}

	// Encryption IVs
	if (!WriteArray(TocFileHandle.Get(), BlockIVs))
	{
		return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write encryption IVs.")));
	}

	// TOC section IVs
	if (!WriteArray(TocFileHandle.Get(), TocSectionIVsToWrite))
	{
		return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write TOC section IVs.")));
	}

	// Compression methods
	ANSICHAR AnsiMethodName[FIoStoreTocResource::CompressionMethodNameLen];

	for (FName MethodName : TocResource.CompressionMethods)
	{
		if (MethodName.IsNone())
		{
			continue;
		}
		FMemory::Memzero(AnsiMethodName, FIoStoreTocResource::CompressionMethodNameLen);
		FCStringAnsi::Strncpy(AnsiMethodName, TCHAR_TO_ANSI(*MethodName.ToString()), FIoStoreTocResource::CompressionMethodNameLen);

		if (!TocFileHandle->Write(reinterpret_cast<const uint8*>(AnsiMethodName), FIoStoreTocResource::CompressionMethodNameLen))
		{
			return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write compression method TOC entry.")));
		}
	}

	// Chunk block signatures
	if (EnumHasAnyFlags(TocHeader.ContainerFlags, EIoContainerFlags::Signed))
	{
		TArray<uint8> TocSignature, BlockSignature;
		check(TocResource.ChunkBlockSignatures.Num() == TocResource.CompressionBlocks.Num());

		FIoStatus SignatureStatus = CreateContainerSignature(
			ContainerSettings.SigningKey,
			TocHeader,
			TocResource.ChunkBlockSignatures,
			TocSignature,
			BlockSignature);

		if (!SignatureStatus .IsOk())
		{
			return SignatureStatus;
		}

		const bool bWriteIVSignature = TocHeader.HasEncryptedTocSections();
		TArray<uint8> IVSignature;

		if (bWriteIVSignature)
		{
			FIoStatus IVSignatureStatus = CreateContainerIVSignature(ContainerSettings.SigningKey, BlockIVs, TocSectionIVsToWrite, IVSignature);

			if (!IVSignatureStatus.IsOk())
			{
				return IVSignatureStatus;
			}

			check(TocSignature.Num() == IVSignature.Num());
		}

		check(TocSignature.Num() == BlockSignature.Num());

		const int32 HashSize = TocSignature.Num();

		bool bSigWriteSuccess = TocFileHandle->Write(reinterpret_cast<const uint8*>(&HashSize), sizeof(int32));
		bSigWriteSuccess = bSigWriteSuccess && TocFileHandle->Write(TocSignature.GetData(), HashSize);
		bSigWriteSuccess = bSigWriteSuccess && TocFileHandle->Write(BlockSignature.GetData(), HashSize);
		bSigWriteSuccess = bSigWriteSuccess && (!bWriteIVSignature || TocFileHandle->Write(IVSignature.GetData(), HashSize));

		if (!bSigWriteSuccess)
		{
			return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write TOC signatures.")));
		}

		if (!WriteArray(TocFileHandle.Get(), TocResource.ChunkBlockSignatures))
		{
			return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write chunk block signatures.")));
		}
	}

	// Patch flags are only written for patch TOCs
	if (EnumHasAnyFlags(TocHeader.ContainerFlags, EIoContainerFlags::Patch))
	{
		TArray<EIoStoreTocPatchFlags> DefaultPatchFlags;
		if (TocResource.PatchFlags.IsEmpty())
		{
			DefaultPatchFlags.SetNumZeroed(TocResource.Header.TocEntryCount);
		}
		const TArray<EIoStoreTocPatchFlags>& PatchFlags = TocResource.PatchFlags.IsEmpty() ? DefaultPatchFlags : TocResource.PatchFlags;
		check(PatchFlags.Num() == TocResource.Header.TocEntryCount);
		if (!WriteArray(TocFileHandle.Get(), PatchFlags))
		{
			return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write patch flags.")));
		}
	}

	// Directory index
	if (bWriteDirectoryIndex)
	{
		const bool bDirectoryIndexWritten = bEncryptTocSections
			? WriteArray(TocFileHandle.Get(), RuntimeBlockView.RightChop(ChunkIdsSize))
			: WriteArray(TocFileHandle.Get(), bEncryptDirectoryIndexOnly ? DirectoryIndexToWrite : TocResource.DirectoryIndexBuffer);

		if (!bDirectoryIndexWritten)
		{
			return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write directory index buffer.")));
		}
	}

	// Meta data (EIoStoreTocReadOptions::ReadTocMeta)
	// Source hashes are read as part of the meta data, so they must stay directly after it and last in the file.
	// Anything added below here will not be reachable by a reader that skips the metas.
	if (bEncryptTocSections)
	{
		if (!WriteArray(TocFileHandle.Get(), ToolingBlock))
		{
			return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write encrypted chunk meta data.")));
		}
	}
	else
	{
		if (!WriteArray(TocFileHandle.Get(), TocResource.ChunkMetas))
		{
			return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write chunk meta data.")));
		}

		if (!WriteArray(TocFileHandle.Get(), TocResource.SourceHashes))
		{
			return FIoStatus(EIoErrorCode::WriteError, FormatLastErrorMessage(TEXT("Failed to write chunk source hashes.")));
		}
	}

	TocFileHandle->Flush(true);

	return TocFileHandle->Tell();
}

FIoStoreTocResourceView FIoStoreTocResource::AsView() const
{
	FIoStoreTocResourceView Result = {};
	Result.Header = Header;
	Result.ChunkIds = ChunkIds;
	Result.ChunkOffsetLengths = ChunkOffsetLengths;
	Result.ChunkPerfectHashSeeds = ChunkPerfectHashSeeds;
	Result.ChunkIndicesWithoutPerfectHash = ChunkIndicesWithoutPerfectHash;
	Result.CompressionBlocks = CompressionBlocks;
	Result.EncryptionIVs = EncryptionIVs;
	Result.TocSectionIVs = TocSectionIVs;
	Result.CompressionMethods = CompressionMethods;
	Result.SignatureHash = SignatureHash;
	Result.ChunkBlockSignatures = ChunkBlockSignatures;
	Result.DirectoryIndexBuffer = DirectoryIndexBuffer;
	Result.ChunkMetas = ChunkMetas;
	Result.LegacyChunkMetas = {};
	Result.SourceHashes = SourceHashes;
	Result.PatchFlags = PatchFlags;
	Result.EncryptedChunkIds = EncryptedChunkIds;
	Result.EncryptedDirectoryIndex = EncryptedDirectoryIndex;
	Result.EncryptedToolingSections = EncryptedToolingSections;
	Result.bDecryptedSections = bDecryptedSections;
	return Result;
}

uint64 FIoStoreTocResource::HashChunkIdWithSeed(int32 Seed, const FIoChunkId& ChunkId)
{
	const uint8* Data = ChunkId.GetData();
	const uint32 DataSize = ChunkId.GetSize();
	uint64 Hash = Seed ? static_cast<uint64>(Seed) : 0xcbf29ce484222325;
	for (uint32 Index = 0; Index < DataSize; ++Index)
	{
		Hash = (Hash * 0x00000100000001B3) ^ Data[Index];
	}
	return Hash;
}

void FIoStoreReader::GetFilenames(TArray<FString>& OutFileList) const
{
	const FIoDirectoryIndexReader& DirectoryIndex = GetDirectoryIndexReader();

	DirectoryIndex.IterateDirectoryIndex(
		FIoDirectoryIndexHandle::RootDirectory(),
		TEXT(""),
		[&OutFileList](FStringView Filename, uint32 TocEntryIndex) -> bool
		{
			OutFileList.AddUnique(FString(Filename));
			return true;
		});
}

void FIoStoreReader::GetFilenamesByBlockIndex(const TArray<int32>& InBlockIndexList, TArray<FString>& OutFileList) const
{
	const FIoDirectoryIndexReader& DirectoryIndex = GetDirectoryIndexReader();

	DirectoryIndex.IterateDirectoryIndex(FIoDirectoryIndexHandle::RootDirectory(), TEXT(""),
		[this, &InBlockIndexList, &OutFileList](FStringView Filename, uint32 TocEntryIndex) -> bool
		{
			for (int32 BlockIndex : InBlockIndexList)
			{
				if (Impl->TocChunkContainsBlockIndex(TocEntryIndex, BlockIndex))
				{
					OutFileList.AddUnique(FString(Filename));
					break;
				}
			}

			return true;
		});
}

namespace UE::IoStore
{

TIoStatusOr<FIoStoreTocHeader> TryReadIoContainerTocHeader(const TCHAR* UTocPath)
{
	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> FileHandle(Ipf.OpenRead(UTocPath));
	if (!FileHandle)
	{
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed) << TEXT("Failed to open IoStore TOC file '") << UTocPath << TEXT("'");
	}

	FIoStoreTocHeader Header;
	if (!FileHandle->Read(reinterpret_cast<uint8*>(&Header), sizeof(FIoStoreTocHeader)))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Failed to read IoStore TOC header from '") << UTocPath << TEXT("'");
	}

	if (FIoStatus Status = ValidateTocHeader(Header, UTocPath); !Status.IsOk())
	{
		return Status;
	}

	FixupTocHeaderPartitions(Header);

	return Header;
}

TIoStatusOr<FHashContainerChunksResult> HashIoContainerChunks(const TCHAR* UTocPath, const TMap<FGuid, FAES::FAESKey>& DecryptionKeys)
{
	struct FChunkEntryInfo
	{
		int32	ChunkIndex = INDEX_NONE;
		int32	PartitionIndex = 0;
		uint64	Offset = 0;
		uint64	Size = 0;
		FIoHash	Hash = FIoHash::Zero;
	};

	struct FPartition
	{
		TUniquePtr<IFileHandle>	FileHandle;
		FString					Path;
	};

	TRACE_CPUPROFILER_EVENT_SCOPE(HashIoContainerChunks);

	FIoStoreTocResource Toc;
	if (FIoStatus Status = FIoStoreTocResource::Read(UTocPath, EIoStoreTocReadOptions::Default, Toc); !Status.IsOk())
	{
		return Status;
	}

	if (Toc.Header.HasEncryptedTocSections())
	{
		const FAES::FAESKey* Key = DecryptionKeys.Find(Toc.Header.EncryptionKeyGuid);

		if (Key == nullptr)
		{
			return FIoStatusBuilder(EIoErrorCode::InvalidEncryptionKey)
				<< TEXT("Missing decryption key for the encrypted chunk IDs in '") << UTocPath << TEXT("'");
		}

		FIoStatus Status = Toc.DecryptSections(*Key);

		if (!Status.IsOk())
		{
			return Status;
		}
	}

	const uint64 CompressionBlockSize	= Toc.Header.CompressionBlockSize;
	const uint64 PartitionSize			= Toc.Header.PartitionSize;
	if (CompressionBlockSize == 0 || PartitionSize == 0)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid compression block size or partition size in '") << UTocPath << TEXT("'");
	}

	TArray<FChunkEntryInfo> Entries;
	Entries.Reserve(Toc.ChunkIds.Num());
	for (int32 ChunkIndex = 0; ChunkIndex < Toc.ChunkIds.Num(); ++ChunkIndex)
	{
		const FIoOffsetAndLength& OffsetLength	= Toc.ChunkOffsetLengths[ChunkIndex];
		const uint64 Offset						= OffsetLength.GetOffset();
		const uint64 Size						= OffsetLength.GetLength();

		const uint64 FirstBlockIndex			= Offset / CompressionBlockSize;
		const uint64 EndBlockIndex				= Align(Offset + Size, CompressionBlockSize) / CompressionBlockSize;

		if (EndBlockIndex > uint64(Toc.CompressionBlocks.Num()))
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc)
				<< TEXT("Invalid compression block range for chunk '") << LexToString(Toc.ChunkIds[ChunkIndex])
				<< TEXT("' in '") << UTocPath << TEXT("'");
		}

		FChunkEntryInfo& Entry = Entries.AddDefaulted_GetRef();
		Entry.ChunkIndex = ChunkIndex;
		if (FirstBlockIndex < EndBlockIndex)
		{
			const uint64 FirstBlockOffset	= Toc.CompressionBlocks[int32(FirstBlockIndex)].GetOffset();
			Entry.PartitionIndex			= int32(FirstBlockOffset / PartitionSize);
			Entry.Offset					= FirstBlockOffset % PartitionSize;

			for (int32 BlockIndex = int32(FirstBlockIndex); BlockIndex < int32(EndBlockIndex); ++BlockIndex)
			{
				const FIoStoreTocCompressedBlockEntry& Block = Toc.CompressionBlocks[BlockIndex];
				const uint64 BlockOffset = Block.GetOffset();
				if (BlockOffset != FirstBlockOffset + Entry.Size || int32(BlockOffset / PartitionSize) != Entry.PartitionIndex)
				{
					return FIoStatusBuilder(EIoErrorCode::CorruptToc)
						<< TEXT("Non-contiguous compression blocks for chunk '") << LexToString(Toc.ChunkIds[ChunkIndex])
						<< TEXT("' in '") << UTocPath << TEXT("'");
				}
				Entry.Size += Align(Block.GetCompressedSize(), FAES::AESBlockSize);
			}
		}
	}

	Algo::Sort(Entries, [](const FChunkEntryInfo& Lhs, const FChunkEntryInfo& Rhs)
	{
		return Lhs.PartitionIndex != Rhs.PartitionIndex ? Lhs.PartitionIndex < Rhs.PartitionIndex : Lhs.Offset < Rhs.Offset;
	});

	const FStringView	ContainerPath = FPathViews::GetBaseFilenameWithPath(UTocPath);
	IPlatformFile&		Ipf = FPlatformFileManager::Get().GetPlatformFile();
	TArray<FPartition>	Partitions;

	Partitions.Reserve(Toc.Header.PartitionCount);
	for (uint32 PartitionIndex = 0; PartitionIndex < Toc.Header.PartitionCount; ++PartitionIndex)
	{
		TStringBuilder<256> PartitionPath;
		PartitionPath << ContainerPath;
		if (PartitionIndex > 0)
		{
			PartitionPath << TEXT("_s") << PartitionIndex;
		}
		PartitionPath << TEXT(".ucas");

		FFileOpenResult OpenResult = Ipf.OpenRead(*PartitionPath, IPlatformFile::EOpenReadFlags::None);
		if (OpenResult.HasError())
		{
			return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
				<< TEXT("Failed to open '") << *PartitionPath << TEXT("' reason: ")
				<< OpenResult.GetError().GetMessage();
		}
		FPartition& Partition	= Partitions.AddDefaulted_GetRef();
		Partition.FileHandle	= OpenResult.StealValue();
		Partition.Path			= PartitionPath.ToView();
	}

	TArray64<uint8> ReadBuffer;
	for (FChunkEntryInfo& Entry : Entries)
	{
		if (Entry.Size == 0)
		{
			continue;
		}

		if (!Partitions.IsValidIndex(Entry.PartitionIndex))
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc)
				<< TEXT("Invalid partition index for chunk '") << LexToString(Toc.ChunkIds[Entry.ChunkIndex])
				<< TEXT("' in '") << UTocPath << TEXT("'");
		}

		ReadBuffer.SetNumUninitialized(int64(Entry.Size), EAllowShrinking::No);

		const FPartition& Partition = Partitions[Entry.PartitionIndex];
		if (!Partition.FileHandle->Seek(int64(Entry.Offset)) || !Partition.FileHandle->Read(ReadBuffer.GetData(), int64(Entry.Size)))
		{
			return FIoStatusBuilder(EIoErrorCode::ReadError)
				<< WriteToString<128>(TEXT("Failed to read "), Entry.Size, TEXT(" bytes at offset "), Entry.Offset)
				<< TEXT(" from '") << Partition.Path << TEXT("'");
		}

		Entry.Hash = FIoHash::HashBuffer(ReadBuffer.GetData(), Entry.Size);
	}

	FHashContainerChunksResult Result;
	Result.HashByChunkId.Reserve(Entries.Num());
	for (const FChunkEntryInfo& Entry : Entries)
	{
		Result.HashByChunkId.Add(Toc.ChunkIds[Entry.ChunkIndex], Entry.Hash);
	}

	return Result;
}

} // namespace UE::IoStore
