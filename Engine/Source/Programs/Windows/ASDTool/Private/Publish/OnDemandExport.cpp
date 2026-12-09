// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Publish/OnDemandExport.h"

#include "ASDFiles/SODBFile.h"
#include "ASDUtils.h"
#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "Commands/ASDToolCommands.h"
#include "Compression/ZstdDictionary.h"
#include "D3D12ShaderUtils.h"
#include "Hash/Blake3.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "IO/IoChunkEncoding.h"
#include "IO/IoContainerId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoHash.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Misc/AES.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Utils/ASDHashUtils.h"

#include <atomic>

THIRD_PARTY_INCLUDES_START
#include "ZstdUE.h"
#include "zstd.h"
#define ZDICT_STATIC_LINKING_ONLY
#include "zdict.h"
THIRD_PARTY_INCLUDES_END

namespace ASDTool::OnDemandExport
{

/** Bump when the export writes other blobs or containers for the same entries, so published containers are rebuilt. */
static constexpr uint32 OnDemandExportVersion = 2;

static const ESODBPartialProgramType PartialProgramTypes[] = { ESODBPartialProgramType::Vertex, ESODBPartialProgramType::Pixel, ESODBPartialProgramType::Mesh };

static bool TryGetKeyHash(const TArray<uint8>& GroupKey, FShaderHash& OutHash)
{
	if (GroupKey.Num() != sizeof(uint64))
	{
		return false;
	}
	uint8 KeyBytes[sizeof(uint64)];
	FMemory::Memcpy(KeyBytes, GroupKey.GetData(), sizeof(KeyBytes));
	OutHash = FShaderHash::FromByteArray(KeyBytes);
	return true;
}

static ASDCore::FOnDemandBlobEntry MakeBlobEntry(const FPSDBEntry& Entry)
{
	ASDCore::FOnDemandBlobEntry BlobEntry;
	BlobEntry.GroupKey = Entry.GroupKey;
	BlobEntry.GroupVersion = Entry.GroupVersion;
	BlobEntry.Values.Reserve(Entry.Values.Num());
	for (int32 Index = 0; Index < Entry.Values.Num(); ++Index)
	{
		ASDCore::FOnDemandBlobValue& Value = BlobEntry.Values.AddDefaulted_GetRef();
		Value.ValueKey = Entry.ValueKeys[Index];
		Value.Type = static_cast<uint32>(Entry.Types[Index]);
		Value.Value = Entry.Values[Index];
	}
	return BlobEntry;
}

static int32 CompareBytes(const TArray<uint8>& A, const TArray<uint8>& B)
{
	const int32 CommonSize = FMath::Min(A.Num(), B.Num());
	const int32 Compare = CommonSize > 0 ? FMemory::Memcmp(A.GetData(), B.GetData(), CommonSize) : 0;
	return Compare != 0 ? Compare : A.Num() - B.Num();
}

static int32 CompareValues(const ASDCore::FOnDemandBlobValue& A, const ASDCore::FOnDemandBlobValue& B)
{
	if (const int32 Compare = CompareBytes(A.ValueKey, B.ValueKey))
	{
		return Compare;
	}
	if (A.Type != B.Type)
	{
		return A.Type < B.Type ? -1 : 1;
	}
	return CompareBytes(A.Value, B.Value);
}

/** Orders entries and values on all their bytes, so the same PSDB content always gives the same payload bytes. */
static void SortBlobEntries(TArray<ASDCore::FOnDemandBlobEntry>& Entries)
{
	for (ASDCore::FOnDemandBlobEntry& Entry : Entries)
	{
		Algo::Sort(Entry.Values, [](const ASDCore::FOnDemandBlobValue& A, const ASDCore::FOnDemandBlobValue& B)
		{
			return CompareValues(A, B) < 0;
		});
	}
	Algo::Sort(Entries, [](const ASDCore::FOnDemandBlobEntry& A, const ASDCore::FOnDemandBlobEntry& B)
	{
		if (const int32 Compare = CompareBytes(A.GroupKey, B.GroupKey))
		{
			return Compare < 0;
		}
		if (A.GroupVersion != B.GroupVersion)
		{
			return A.GroupVersion < B.GroupVersion;
		}
		if (A.Values.Num() != B.Values.Num())
		{
			return A.Values.Num() < B.Values.Num();
		}
		for (int32 Index = 0; Index < A.Values.Num(); ++Index)
		{
			if (const int32 Compare = CompareValues(A.Values[Index], B.Values[Index]))
			{
				return Compare < 0;
			}
		}
		return false;
	});
}

bool BuildLibraryBlobs(
	const ShaderIndex::FLibraryAssignment& Library,
	TConstArrayView<FPSDBEntry> Entries,
	TArray<FLibraryBlob>& OutBlobs,
	FLibraryExportStats& OutStats)
{
	OutBlobs.Reset();
	OutStats = FLibraryExportStats();
	OutStats.NumEntries = Entries.Num();
	OutStats.NumGroups = Library.Groups.Num();
	if (Library.Groups.IsEmpty() && !Library.Shaders.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: library '%ls' has no shader groups (version 1 library assignment?)", *Library.Name);
		return false;
	}

	// A shader can sit in several groups (dedup across shader maps is per library, not per group)
	TMap<FShaderHash, TArray<int32, TInlineAllocator<1>>> ComputeKeyToGroups;
	TMap<FShaderHash, TArray<int32, TInlineAllocator<1>>> PartialKeyToGroups;
	for (int32 GroupIndex = 0; GroupIndex < Library.Groups.Num(); ++GroupIndex)
	{
		for (const int32 ShaderIndex : Library.Groups[GroupIndex].ShaderIndices)
		{
			const FShaderHash& Hash = Library.Shaders[ShaderIndex];
			ComputeKeyToGroups.FindOrAdd(Hash).AddUnique(GroupIndex);
			// The assignment does not carry the frequency or pipeline usage, so every type and variant is a candidate;
			// keys that no entry uses are never looked up.
			for (const ESODBPartialProgramType PartialType : PartialProgramTypes)
			{
				const EShaderFrequency Frequency = GetPartialProgramFrequency(PartialType);
				ForEachPartialProgramVariant(Frequency, GetPartialProgramVariantFlags(Frequency), [&PartialKeyToGroups, &Hash, PartialType, GroupIndex](EShaderPipelineUsageFlags Variant)
				{
					PartialKeyToGroups.FindOrAdd(MakePartialKeyHash(Hash, PartialType, Variant)).AddUnique(GroupIndex);
				});
			}
		}
	}

	TArray<TArray<int32>> GroupEntryIndices;
	GroupEntryIndices.SetNum(Library.Groups.Num());
	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		FShaderHash KeyHash;
		const TArray<int32, TInlineAllocator<1>>* Groups = nullptr;
		if (TryGetKeyHash(Entries[EntryIndex].GroupKey, KeyHash))
		{
			Groups = ComputeKeyToGroups.Find(KeyHash);
			if (Groups)
			{
				++OutStats.NumComputeEntries;
			}
			else
			{
				Groups = PartialKeyToGroups.Find(KeyHash);
				OutStats.NumPartialEntries += Groups ? 1 : 0;
			}
		}
		if (!Groups)
		{
			++OutStats.NumUnmappedEntries;
			continue;
		}
		for (const int32 GroupIndex : *Groups)
		{
			GroupEntryIndices[GroupIndex].Add(EntryIndex);
		}
	}

	for (int32 GroupIndex = 0; GroupIndex < Library.Groups.Num(); ++GroupIndex)
	{
		const TArray<int32>& EntryIndices = GroupEntryIndices[GroupIndex];
		if (EntryIndices.IsEmpty())
		{
			continue;
		}
		const ShaderIndex::FShaderGroupAssignment& Group = Library.Groups[GroupIndex];

		TArray<ASDCore::FOnDemandBlobEntry> BlobEntries;
		BlobEntries.Reserve(EntryIndices.Num());
		for (const int32 EntryIndex : EntryIndices)
		{
			const FPSDBEntry& Entry = Entries[EntryIndex];
			if (Entry.ValueKeys.Num() != Entry.Values.Num() || Entry.Types.Num() != Entry.Values.Num())
			{
				UE_LOGF(LogASDTool, Error, "OnDemandExport: %ls: a PSDB entry has %d values, %d value keys and %d types",
					*Library.Name, Entry.Values.Num(), Entry.ValueKeys.Num(), Entry.Types.Num());
				return false;
			}
			BlobEntries.Add(MakeBlobEntry(Entry));
		}
		SortBlobEntries(BlobEntries);

		FLibraryBlob& Out = OutBlobs.AddDefaulted_GetRef();
		Out.BlobChunkId = ASDCore::GetOnDemandBlobChunkId(Group.ChunkId);

		FString Error;
		TArray<ASDCore::FOnDemandBlobEntry> RoundTrip;
		if (!ASDCore::WriteOnDemandBlobPayload(BlobEntries, Out.Payload)
			|| static_cast<uint64>(Out.Payload.Num()) > ASDCore::MaxOnDemandBlobPayloadSize
			|| !ASDCore::ReadOnDemandBlobPayload(Out.Payload, RoundTrip, Error)
			|| RoundTrip.Num() != BlobEntries.Num())
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: %ls: payload of group %ls (%lld bytes, max %llu) does not serialize or round trip: %ls",
				*Library.Name, *LexToString(Group.ChunkId), Out.Payload.Num(), ASDCore::MaxOnDemandBlobPayloadSize, *Error);
			return false;
		}
		OutStats.PayloadBytes += Out.Payload.Num();
	}
	OutStats.NumBlobs = OutBlobs.Num();
	return true;
}

//--------------------------------------------------------------------------------------------------
// zstd blob compressor
//--------------------------------------------------------------------------------------------------

/**
 * zstd at a fixed level, against a dictionary trained on the container's own payloads. The dictionary is digested
 * once (ZSTD_CDict), so a call does not pay for it again. Core's FCompression only offers levels 1, 3 and 19, so
 * compression calls zstd directly; training, and the decode the export checks every blob with, go through Core.
 */
/** Segment size (k) of zstd's fastCover trainer. On the install-on-demand libraries every k from 537 to 1998 trains
 *  within 0.1 points of the others; the search zstd's optimizer runs picked 50, 2 to 3 points worse at 4 to 8 times
 *  the training time. */
static constexpr uint32 ZstdDictionarySegmentSize = 1024;

/**
 * Trains a dictionary of up to MaxSize bytes with fixed fastCover parameters; empty when zstd cannot. Not thread-safe:
 * zstd's trainer writes a file static, so the export runs one training at a time instead of taking Core's
 * TrainDictionary, which serializes every caller behind one lock and searches the parameters.
 */
static TArray<uint8> TrainZstdDictionary(TConstArrayView<TConstArrayView<uint8>> Samples, int32 MaxSize)
{
	// The trainer counts the sequences of this length in each sample, so shorter samples add nothing
	constexpr unsigned DmerSize = 8;
	int64 TotalSize = 0;
	for (const TConstArrayView<uint8>& Sample : Samples)
	{
		TotalSize += Sample.Num() >= static_cast<int32>(DmerSize) ? Sample.Num() : 0;
	}
	if (TotalSize >= MAX_uint32)
	{
		UE_LOGF(LogASDTool, Warning, "OnDemandExport: zstd's trainer takes less than 4 GiB of samples, not %lld bytes", TotalSize);
		return {};
	}
	TArray64<uint8> Concatenated;
	Concatenated.Reserve(TotalSize);
	TArray<size_t> SampleSizes;
	SampleSizes.Reserve(Samples.Num());
	for (const TConstArrayView<uint8>& Sample : Samples)
	{
		if (Sample.Num() >= static_cast<int32>(DmerSize))
		{
			Concatenated.Append(Sample.GetData(), Sample.Num());
			SampleSizes.Add(static_cast<size_t>(Sample.Num()));
		}
	}

	ZDICT_fastCover_params_t Params = {};
	Params.k = ZstdDictionarySegmentSize;
	Params.d = DmerSize;
	Params.f = 20;           // zstd's default
	Params.accel = 1;        // zstd's default
	Params.splitPoint = 1.0; // Train on every sample; only the parameter search holds some back to test with
	Params.zParams.compressionLevel = ZSTD_CLEVEL_DEFAULT;
	TArray<uint8> Dictionary;
	Dictionary.SetNumUninitialized(MaxSize);
	const size_t Size = ZDICT_trainFromBuffer_fastCover(Dictionary.GetData(), Dictionary.Num(), Concatenated.GetData(),
		SampleSizes.GetData(), static_cast<unsigned>(SampleSizes.Num()), Params);
	if (ZDICT_isError(Size))
	{
		UE_LOGF(LogASDTool, Display, "OnDemandExport: zstd's trainer failed on %d samples: %hs", SampleSizes.Num(), ZDICT_getErrorName(Size));
		return {};
	}
	Dictionary.SetNum(static_cast<int32>(Size));
	return Dictionary;
}

class FZstdBlobCompressor final : public IBlobCompressor
{
public:
	FZstdBlobCompressor(int32 InLevel, int32 InDictionarySize)
		: Level(InLevel)
		, DictionarySize(InDictionarySize)
	{
	}

	virtual ~FZstdBlobCompressor() override
	{
		for (ZSTD_CCtx* Context : FreeContexts)
		{
			ZSTD_freeCCtx(Context);
		}
		ZSTD_freeCDict(PreparedDictionary);
	}

	virtual ASDCore::EOnDemandBlobCompression GetCompression() const override
	{
		return ASDCore::EOnDemandBlobCompression::Zstd;
	}

	virtual bool Prepare(TConstArrayView<TConstArrayView64<uint8>> Payloads, TArray<uint8>& OutDictionary) override
	{
		OutDictionary.Reset();
		if (PreparedDictionary || RegisteredDictionary)
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: a zstd blob compressor is prepared once");
			return false;
		}

		int64 TotalBytes = 0;
		for (const TConstArrayView64<uint8>& Payload : Payloads)
		{
			TotalBytes += Payload.Num();
		}
		// zstd's trainer wants the samples to be many times the dictionary; a container with less than that is
		// small enough to go without one
		const int32 TargetSize = static_cast<int32>(FMath::Min<int64>(DictionarySize, TotalBytes / MinSampleBytesPerDictionaryByte));
		if (TargetSize < MinDictionarySize || Payloads.Num() < MinSamples)
		{
			return true;
		}

		// Samples spread evenly over the container, so the training time is bounded and every part is seen; the step
		// never leaves fewer than MinSamples, and total sampled bytes stay within MaxTrainBytes.
		const int32 Step = static_cast<int32>(FMath::Clamp<int64>(FMath::DivideAndRoundUp<int64>(TotalBytes, MaxTrainBytes), 1, Payloads.Num() / MinSamples));
		TArray<TConstArrayView<uint8>> Samples;
		Samples.Reserve(Payloads.Num() / Step + 1);
		int64 SampledBytes = 0;
		for (int32 Index = 0; Index < Payloads.Num(); Index += Step)
		{
			const int64 Size = Payloads[Index].Num();
			if (Size <= MAX_int32 && SampledBytes + Size <= MaxTrainBytes)
			{
				Samples.Emplace(Payloads[Index].GetData(), static_cast<int32>(Size));
				SampledBytes += Size;
			}
		}
		if (Samples.Num() < MinSamples)
		{
			return true;
		}
		const int32 EffectiveTargetSize = static_cast<int32>(FMath::Min<int64>(TargetSize, SampledBytes / MinSampleBytesPerDictionaryByte));
		if (EffectiveTargetSize < MinDictionarySize)
		{
			return true;
		}
		TArray<uint8> Dictionary = TrainZstdDictionary(Samples, EffectiveTargetSize);
		if (Dictionary.IsEmpty())
		{
			UE_LOGF(LogASDTool, Warning, "OnDemandExport: zstd could not train a dictionary on %d samples; compressing without one", Samples.Num());
			return true;
		}

		// Registered so the blobs decode by the dictionary ID in their frame, the way the runtime decodes them
		RegisteredDictionary = UE::Compression::Zstd::RegisterDictionary(Dictionary);
		PreparedDictionary = ZSTD_createCDict(Dictionary.GetData(), Dictionary.Num(), Level);
		if (!RegisteredDictionary || !PreparedDictionary)
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: zstd rejected the %d byte dictionary it trained", Dictionary.Num());
			return false;
		}
		OutDictionary = MoveTemp(Dictionary);
		return true;
	}

	virtual bool Compress(TConstArrayView64<uint8> Payload, TArray64<uint8>& OutStored) const override
	{
		ZSTD_CCtx* Context = AcquireContext();
		if (!Context)
		{
			return false;
		}
		ON_SCOPE_EXIT
		{
			FScopeLock Lock(&ContextLock);
			FreeContexts.Add(Context);
		};

		OutStored.SetNumUninitialized(static_cast<int64>(ZSTD_compressBound(static_cast<size_t>(Payload.Num()))));
		// The checksum catches a payload decoded against other dictionary bytes under the same dictionary ID, as Core's
		// own dictionary frames do. The frame declares its content size, which the reader checks before it allocates.
		size_t Size = ZSTD_CCtx_reset(Context, ZSTD_reset_session_and_parameters);
		if (!ZSTD_isError(Size))
		{
			Size = ZSTD_CCtx_setParameter(Context, ZSTD_c_checksumFlag, 1);
		}
		if (!ZSTD_isError(Size))
		{
			Size = PreparedDictionary ? ZSTD_CCtx_refCDict(Context, PreparedDictionary) : ZSTD_CCtx_setParameter(Context, ZSTD_c_compressionLevel, Level);
		}
		if (!ZSTD_isError(Size))
		{
			Size = ZSTD_compress2(Context, OutStored.GetData(), OutStored.Num(), Payload.GetData(), Payload.Num());
		}
		if (ZSTD_isError(Size))
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: zstd failed to compress %lld bytes: %hs", Payload.Num(), ZSTD_getErrorName(Size));
			OutStored.Reset();
			return false;
		}
		OutStored.SetNum(static_cast<int64>(Size), EAllowShrinking::No);
		return true;
	}

private:
	static constexpr int32 MinSampleBytesPerDictionaryByte = 16;
	static constexpr int32 MinDictionarySize = 16 << 10;
	static constexpr int32 MinSamples = 32;
	static constexpr int64 MaxTrainBytes = 128ll << 20;

	/** A context holds the match tables of a level, so they are kept and handed from call to call. */
	ZSTD_CCtx* AcquireContext() const
	{
		{
			FScopeLock Lock(&ContextLock);
			if (!FreeContexts.IsEmpty())
			{
				return FreeContexts.Pop(EAllowShrinking::No);
			}
		}
		return ZSTD_createCCtx();
	}

	const int32 Level;
	const int32 DictionarySize;
	TSharedPtr<const UE::Compression::Zstd::FRegisteredDictionary> RegisteredDictionary;
	ZSTD_CDict* PreparedDictionary = nullptr;
	mutable FCriticalSection ContextLock;
	mutable TArray<ZSTD_CCtx*> FreeContexts;
};

TUniquePtr<IBlobCompressor> MakeZstdBlobCompressor(int32 Level, int32 DictionarySize)
{
	return MakeUnique<FZstdBlobCompressor>(Level, DictionarySize);
}

//--------------------------------------------------------------------------------------------------
// Container
//--------------------------------------------------------------------------------------------------

bool EncodeChunk(const FIoChunkId& ChunkId, TConstArrayView64<uint8> Raw, FEncodedChunk& OutChunk)
{
	FIoChunkEncodingParams EncodingParams;
	EncodingParams.CompressionFormat = NAME_Oodle;
	EncodingParams.BlockSize = CompressionBlockSize;

	OutChunk = FEncodedChunk();
	OutChunk.ChunkId = ChunkId;
	OutChunk.RawSize = static_cast<uint64>(Raw.Num());
	FIoBuffer EncodedHeader;
	if (!FIoChunkEncoding::Encode(EncodingParams, FMemoryView(Raw.GetData(), static_cast<uint64>(Raw.Num())), EncodedHeader, OutChunk.EncodedBlocks, OutChunk.BlockSizes))
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: cannot encode chunk %ls (%lld bytes)", *LexToString(ChunkId), Raw.Num());
		return false;
	}

	// Blocks are stored AES-aligned; the hash covers the aligned block, the size is the unaligned one
	OutChunk.BlockHashes.Reserve(OutChunk.BlockSizes.Num());
	FMemoryView Remaining = OutChunk.EncodedBlocks.GetView();
	for (const uint32 EncodedBlockSize : OutChunk.BlockSizes)
	{
		const FMemoryView Block = Remaining.Left(Align(EncodedBlockSize, FAES::AESBlockSize));
		if (Block.GetSize() != Align(EncodedBlockSize, FAES::AESBlockSize))
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: chunk %ls encoded to fewer bytes than its block sizes add up to", *LexToString(ChunkId));
			return false;
		}
		OutChunk.BlockHashes.Add(FIoChunkEncoding::HashBlock(Block));
		Remaining += Block.GetSize();
	}
	if (!Remaining.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: chunk %ls encoded to more bytes than its block sizes add up to", *LexToString(ChunkId));
		return false;
	}
	return true;
}

FIoHash ComputeOnDemandInputsId(const ShaderIndex::FLibraryAssignment& Library)
{
	FBlake3 Hasher;
	UpdateLenString(Hasher, TEXT("ASD_ONDEMAND_INPUTS"));
	UpdatePOD(Hasher, OnDemandExportVersion);
	UpdatePOD(Hasher, ASDCore::OnDemandBlobVersion);
	UpdatePOD(Hasher, DefaultZstdLevel);
	UpdatePOD(Hasher, DefaultZstdDictionarySize);
	UpdatePOD(Hasher, CompressionBlockSize);
	UpdatePOD(Hasher, DefaultMaxPartitionSize);
	UpdateLenString(Hasher, Library.CodeContainer);

	UpdatePOD(Hasher, static_cast<uint64>(Library.Groups.Num()));
	for (const ShaderIndex::FShaderGroupAssignment& Group : Library.Groups)
	{
		UpdateLenBytes(Hasher, Group.ChunkId.GetData(), Group.ChunkId.GetSize());
		UpdatePOD(Hasher, static_cast<uint64>(Group.ShaderIndices.Num()));
		for (const int32 ShaderIndex : Group.ShaderIndices)
		{
			const FShaderHash& Hash = Library.Shaders[ShaderIndex];
			UpdateLenBytes(Hasher, &Hash, sizeof(Hash));
		}
	}
	return FIoHash(Hasher.Finalize());
}

FString GetOnDemandContainerName(const FString& IADContainer, const FString& AdapterFamily, uint64 ABI)
{
	return FString::Printf(TEXT("%s-asd-%s-%llu"), *IADContainer, *ASDCore::SanitizeAdapterFamilyName(AdapterFamily).ToLower(), ABI);
}

FString GetOnDemandTocFileName(const FString& PSDBFileName)
{
	return PSDBFileName + UE::IoStore::Serialization::FOnDemandFileExt::Toc;
}

static FString GetPartitionPath(const FString& OutputDir, const FIoHash& Hash)
{
	const FString HashString = LexToString(Hash);
	return OutputDir / TEXT("chunks") / HashString.Left(2) / HashString + UE::IoStore::Serialization::FOnDemandFileExt::Partition;
}

bool WriteContainer(TConstArrayView<FEncodedChunk> Chunks, const FContainerConfig& Config, FContainerResult& OutResult)
{
	using namespace UE::IoStore::Serialization;

	OutResult = FContainerResult();
	if (Config.TocFileName.IsEmpty() || Config.ContainerName.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: a container needs a name and a TOC file name");
		return false;
	}
	if (Config.MaxPartitionSize < 0)
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: invalid partition size %d for '%ls'", Config.MaxPartitionSize, *Config.ContainerName);
		return false;
	}

	// Identifies the container content in the TOC; the real .utoc hash does not exist, there is no .utoc
	FIoHashBuilder ContentHash;
	for (const FEncodedChunk& Chunk : Chunks)
	{
		ContentHash.Update(Chunk.ChunkId.GetData(), Chunk.ChunkId.GetSize());
		ContentHash.Update(Chunk.EncodedBlocks.GetData(), Chunk.EncodedBlocks.GetSize());
	}

	FOnDemandTocWriter Writer;
	Writer.SetMetadata(Config.BuildVersion, Config.TargetPlatform);
	Writer.SetChunksDirectory(FString());
	Writer.SetHostGroup(Config.HostGroupName);
	Writer.BeginContainer(
		Config.ContainerName,
		FIoContainerId::FromName(FName(Config.ContainerName)),
		ContentHash.Finalize(),
		FGuid(),
		CompressionBlockSize,
		static_cast<uint32>(EIoContainerFlags::Compressed | EIoContainerFlags::OnDemand),
		EOnDemandContainerEntryFlags::InstallOnDemand,
		FIoBuffer());

	int32 Partition = INDEX_NONE;
	uint64 PartitionSize = 0;
	bool bWriteFailed = false;
	auto EndPartition = [&Writer, &Config, &OutResult, &Partition, &PartitionSize, &bWriteFailed]()
	{
		FIoHash Hash;
		const FIoBuffer Data = Writer.EndPartition(Partition, Hash);
		Partition = INDEX_NONE;
		PartitionSize = 0;
		++OutResult.NumPartitions;

		const FString Path = GetPartitionPath(Config.OutputDir, Hash);
		if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), /*Tree=*/true)
			|| !ASDCore::WriteBufferToFileAtomically(TArrayView64<const uint8>(Data.GetData(), static_cast<int64>(Data.GetSize())), Path))
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: cannot write partition '%ls'", *Path);
			bWriteFailed = true;
		}
	};

	TSet<FIoChunkId> SeenChunkIds;
	for (const FEncodedChunk& Chunk : Chunks)
	{
		bool bAlreadySeen = false;
		SeenChunkIds.Add(Chunk.ChunkId, &bAlreadySeen);
		if (bAlreadySeen)
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: chunk %ls is listed twice for '%ls'", *LexToString(Chunk.ChunkId), *Config.ContainerName);
			return false;
		}

		// The TOC stores chunk sizes and partition offsets in 32 bits; a partition is under the limit or a single chunk
		const uint64 EncodedSize = Chunk.EncodedBlocks.GetSize();
		if (Chunk.RawSize > MAX_uint32 || EncodedSize > MAX_uint32)
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: chunk %ls of '%ls' is too large for a container (%llu raw, %llu encoded bytes)",
				*LexToString(Chunk.ChunkId), *Config.ContainerName, Chunk.RawSize, EncodedSize);
			return false;
		}

		// Same rule as IasTool Upload: a chunk that would reach the limit starts a new partition, 0 is one chunk per partition
		if (PartitionSize > 0 && PartitionSize + EncodedSize >= static_cast<uint64>(Config.MaxPartitionSize))
		{
			EndPartition();
		}
		if (Partition == INDEX_NONE)
		{
			Partition = Writer.BeginPartition();
		}
		PartitionSize = Writer.AddChunk(Partition, Chunk.ChunkId, Chunk.EncodedBlocks, Chunk.BlockSizes, Chunk.BlockHashes, Chunk.RawSize);

		++OutResult.NumChunks;
		OutResult.EncodedBytes += static_cast<int64>(EncodedSize);
	}
	if (Partition != INDEX_NONE)
	{
		EndPartition();
	}
	if (bWriteFailed)
	{
		return false;
	}
	Writer.EndContainer(NAME_Oodle);

	OutResult.TocPath = Config.OutputDir / Config.TocFileName;
	if (!IFileManager::Get().MakeDirectory(*Config.OutputDir, /*Tree=*/true))
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: cannot create '%ls'", *Config.OutputDir);
		return false;
	}
	const TIoStatusOr<uint64> TocStatus = Writer.Write(OutResult.TocPath);
	if (!TocStatus.IsOk())
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: cannot write TOC '%ls': %ls", *OutResult.TocPath, *TocStatus.Status().ToString());
		return false;
	}
	if (!ASDCore::HashFileContents(OutResult.TocPath, OutResult.TocId, OutResult.TocSize))
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: cannot hash TOC '%ls'", *OutResult.TocPath);
		return false;
	}

	// Read back with the runtime's reader: the TOC must name exactly the chunks written
	TIoStatusOr<V2::FOnDemandTocReader> ReaderStatus = V2::FOnDemandTocReader::Read(OutResult.TocPath);
	if (!ReaderStatus.IsOk())
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: written TOC '%ls' does not read back: %ls", *OutResult.TocPath, *ReaderStatus.Status().ToString());
		return false;
	}
	V2::FOnDemandTocReader Reader = ReaderStatus.ConsumeValueOrDie();
	if (Reader.Containers().Num() != 1)
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: written TOC '%ls' has %d containers", *OutResult.TocPath, Reader.Containers().Num());
		return false;
	}
	FOnDemandTocStorage Storage;
	TIoStatusOr<V2::FOnDemandContainerTocView> ViewStatus = Reader.ReadContainer(Reader.Containers()[0], Storage, V2::EOnDemandTocReaderOptions::None);
	if (!ViewStatus.IsOk() || ViewStatus.ValueOrDie().ChunkIds.Num() != OutResult.NumChunks)
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: written TOC '%ls' does not list the %d chunks written", *OutResult.TocPath, OutResult.NumChunks);
		return false;
	}
	for (const FIoChunkId& ReadChunkId : ViewStatus.ValueOrDie().ChunkIds)
	{
		if (!SeenChunkIds.Contains(ReadChunkId))
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: written TOC '%ls' lists unexpected chunk %ls", *OutResult.TocPath, *LexToString(ReadChunkId));
			return false;
		}
	}
	return true;
}

bool ListContainerPartitions(const FString& TocPath, TArray<FContainerPartition>& OutPartitions)
{
	using namespace UE::IoStore::Serialization;

	OutPartitions.Reset();
	TIoStatusOr<V2::FOnDemandTocReader> ReaderStatus = V2::FOnDemandTocReader::Read(TocPath);
	if (!ReaderStatus.IsOk())
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: cannot read TOC '%ls': %ls", *TocPath, *ReaderStatus.Status().ToString());
		return false;
	}
	V2::FOnDemandTocReader Reader = ReaderStatus.ConsumeValueOrDie();
	if (Reader.Containers().IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: TOC '%ls' has no containers", *TocPath);
		return false;
	}
	const FString TocDir = FPaths::GetPath(TocPath);
	TMap<FIoHash, int64> SeenSizes;
	for (int32 ContainerIndex = 0; ContainerIndex < Reader.Containers().Num(); ++ContainerIndex)
	{
		FOnDemandTocStorage Storage;
		TIoStatusOr<V2::FOnDemandContainerTocView> ViewStatus = Reader.ReadContainer(Reader.Containers()[ContainerIndex], Storage, V2::EOnDemandTocReaderOptions::None);
		if (!ViewStatus.IsOk())
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: cannot read a container of TOC '%ls': %ls", *TocPath, *ViewStatus.Status().ToString());
			return false;
		}
		for (const V2::FOnDemandPartitionEntry& Partition : ViewStatus.ValueOrDie().PartitionEntries)
		{
			const int64 Size = static_cast<int64>(Partition.Size);
			if (const int64* ExistingSize = SeenSizes.Find(Partition.Hash))
			{
				if (*ExistingSize != Size)
				{
					UE_LOGF(LogASDTool, Error, "OnDemandExport: TOC '%ls' lists partition %ls with conflicting sizes (%lld vs %lld)",
						*TocPath, *LexToString(Partition.Hash), *ExistingSize, Size);
					return false;
				}
				continue;
			}
			SeenSizes.Add(Partition.Hash, Size);
			OutPartitions.Add({ GetPartitionPath(TocDir, Partition.Hash), Partition.Hash, Size });
		}
	}
	return true;
}

bool BuildContainerBlobs(const ShaderIndex::FLibraryAssignment& Library, TConstArrayView<FPSDBEntry> Entries, FContainerExport& OutExport)
{
	OutExport = FContainerExport();
	const double Start = FPlatformTime::Seconds();
	const bool bBlobsOk = BuildLibraryBlobs(Library, Entries, OutExport.Blobs, OutExport.Stats);
	OutExport.Stats.BlobsSeconds = FPlatformTime::Seconds() - Start;
	if (!bBlobsOk)
	{
		return false;
	}
	if (OutExport.Blobs.IsEmpty() && OutExport.Stats.NumEntries > 0)
	{
		UE_LOGF(LogASDTool, Error, "OnDemandExport: none of the %d entries of library '%ls' is in one of its %d shader groups; the library assignment is not the one the SODB was generated with",
			OutExport.Stats.NumEntries, *Library.Name, OutExport.Stats.NumGroups);
		return false;
	}
	return true;
}

bool TrainContainerDictionary(IBlobCompressor& Compressor, FContainerExport& InOutExport)
{
	TArray<TConstArrayView64<uint8>> Payloads;
	Payloads.Reserve(InOutExport.Blobs.Num());
	for (const FLibraryBlob& Blob : InOutExport.Blobs)
	{
		Payloads.Emplace(Blob.Payload.GetData(), Blob.Payload.Num());
	}
	const double Start = FPlatformTime::Seconds();
	const bool bPrepareOk = Compressor.Prepare(Payloads, InOutExport.Dictionary);
	InOutExport.Stats.DictionarySeconds = FPlatformTime::Seconds() - Start;
	InOutExport.Stats.DictionaryBytes = InOutExport.Dictionary.Num();
	return bPrepareOk;
}

bool WriteContainerExport(
	const ShaderIndex::FLibraryAssignment& Library,
	FContainerExport& InOutExport,
	const FString& AdapterFamily,
	uint64 ABI,
	const IBlobCompressor& Compressor,
	const FContainerConfig& Config,
	FContainerResult& OutResult)
{
	OutResult = FContainerResult();
	if (InOutExport.Blobs.IsEmpty())
	{
		return true;
	}
	TArray<FLibraryBlob>& Blobs = InOutExport.Blobs;
	const TArray<uint8>& Dictionary = InOutExport.Dictionary;
	FLibraryExportStats& OutStats = InOutExport.Stats;
	double PhaseStart = FPlatformTime::Seconds();

	// The dictionary goes first: the client needs it before any blob
	const int32 FirstBlobChunk = Dictionary.IsEmpty() ? 0 : 1;
	TArray<FEncodedChunk> Chunks;
	Chunks.SetNum(FirstBlobChunk + Blobs.Num());
	ASDCore::FOnDemandBlobHeader Header;
	Header.AdapterFamily = AdapterFamily;
	Header.ABI = ABI;
	Header.Compression = Compressor.GetCompression();
	if (!Dictionary.IsEmpty())
	{
		Header.DictionaryChunkId = ASDCore::GetOnDemandDictionaryChunkId(FIoHash::HashBuffer(Dictionary.GetData(), Dictionary.Num()));
		if (!EncodeChunk(Header.DictionaryChunkId, TConstArrayView64<uint8>(Dictionary.GetData(), Dictionary.Num()), Chunks[0]))
		{
			return false;
		}
	}

	std::atomic<bool> bFailed{ false };
	std::atomic<int64> BlobBytes{ 0 };
	ParallelFor(Blobs.Num(), [&Blobs, &Chunks, &Compressor, &Header, &Library, &bFailed, &BlobBytes, FirstBlobChunk](int32 Index)
	{
		FLibraryBlob& Blob = Blobs[Index];
		ASDCore::FOnDemandBlobHeader BlobHeader = Header;
		BlobHeader.RawPayloadSize = static_cast<uint64>(Blob.Payload.Num());

		TArray64<uint8> Stored;
		TArray64<uint8> Bytes;
		FString Error;
		bool bOk = Compressor.Compress(Blob.Payload, Stored);
		if (!bOk)
		{
			Error = TEXT("compression failed");
		}
		else if (!ASDCore::WriteOnDemandBlob(BlobHeader, Stored, Bytes))
		{
			Error = TEXT("header does not serialize");
			bOk = false;
		}

		// Read back the way the client reads it, down to the payload bytes
		ASDCore::FOnDemandBlobHeader ReadHeader;
		TConstArrayView64<uint8> ReadStored;
		TArray64<uint8> ReadPayload;
		bOk = bOk
			&& ASDCore::ReadOnDemandBlobHeader(Bytes, ReadHeader, ReadStored, Error)
			&& ASDCore::DecompressOnDemandBlobPayload(ReadHeader, ReadStored, ReadPayload, Error);
		if (bOk && (ReadPayload.Num() != Blob.Payload.Num() || FMemory::Memcmp(ReadPayload.GetData(), Blob.Payload.GetData(), Blob.Payload.Num()) != 0))
		{
			Error = TEXT("payload reads back different");
			bOk = false;
		}
		if (!bOk)
		{
			UE_LOGF(LogASDTool, Error, "OnDemandExport: %ls: blob %ls does not compress or read back: %ls", *Library.Name, *LexToString(Blob.BlobChunkId), *Error);
			bFailed = true;
			return;
		}
		Blob.Payload.Empty();
		BlobBytes += Bytes.Num();
		if (!EncodeChunk(Blob.BlobChunkId, Bytes, Chunks[FirstBlobChunk + Index]))
		{
			bFailed = true;
		}
	});
	OutStats.CompressSeconds = FPlatformTime::Seconds() - PhaseStart;
	if (bFailed)
	{
		return false;
	}
	OutStats.BlobBytes = BlobBytes.load();
	PhaseStart = FPlatformTime::Seconds();
	const bool bWriteOk = WriteContainer(Chunks, Config, OutResult);
	OutStats.WriteSeconds = FPlatformTime::Seconds() - PhaseStart;
	return bWriteOk;
}

} // namespace ASDTool::OnDemandExport
