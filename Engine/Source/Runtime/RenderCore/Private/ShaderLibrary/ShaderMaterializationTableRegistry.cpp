// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderLibrary/ShaderMaterializationTableRegistry.h"
#include "HAL/LowLevelMemTracker.h"
#include "IShaderRuntime.h"
#include "IShaderRuntimeMaterializer.h"
#include "ShaderRuntimeRegistry.h"
#include "ShaderCodeArchive.h"
#include "IO/IoDispatcher.h"
#include "Serialization/MemoryReader.h"
#include "ShaderLibrary/ShaderCodeArchiveInternal.h"
#include "Serialization/MemoryWriter.h"
#include "HAL/IConsoleManager.h"
#include "oodle2.h"

inline constexpr uint64 GMaterializationChunkMagic = 0x4B4E484354414D53ull;
inline constexpr uint32 GMaterializationChunkVersion = 1;

static TAutoConsoleVariable<int32> CVarShaderCodeLibraryDictionaryDecodeSlots(
	TEXT("r.ShaderCodeLibrary.Dictionary.DecodeSlots"),
	32,
	TEXT("Decode buffers with the group dictionary in front"),
	ECVF_ReadOnly);

struct FShaderMaterializationChunkHeader
{
	/** Chunk identity */
	uint64 Magic = GMaterializationChunkMagic;

	/** Chunk layout revision */
	uint32 Version = GMaterializationChunkVersion;

	/** Canonical table bytes */
	uint64 TableBytes = 0;

	/** Group dictionary bytes */
	uint64 DictionaryBytes = 0;

	friend FArchive& operator<<(FArchive& Ar, FShaderMaterializationChunkHeader& Header)
	{
		return Ar << Header.Magic << Header.Version << Header.TableBytes << Header.DictionaryBytes;
	}
};

FShaderMaterializationTable::~FShaderMaterializationTable()
{
	if (CanonicalTable)
	{
		UE_LOGF(LogShaderLibrary, Display, "FShaderMaterializationTableRegistry: Unloading canonical table");
		Materializer->Discard(CanonicalTable);
		CanonicalTable = nullptr;
	}
}

bool FShaderMaterializationTable::DecompressGroup(uint8* Out, int64 OutSize, const uint8* Compressed, int64 CompressedSize)
{
	return Decoder && Decoder->Decompress(Out, OutSize, Compressed, CompressedSize);
}

void ShaderMaterializationChunk::Write(TConstArrayView<uint8> Table, TConstArrayView<uint8> Dictionary, TArray<uint8>& Out)
{
	FShaderMaterializationChunkHeader Header;
	Header.TableBytes = Table.Num();
	Header.DictionaryBytes = Dictionary.Num();

	Out.Reset();
	FMemoryWriter Ar(Out);
	Ar << Header;
	Out.Append(Table.GetData(), Table.Num());
	Out.Append(Dictionary.GetData(), Dictionary.Num());
}

bool ShaderMaterializationChunk::Read(TConstArrayView<uint8> Chunk, TConstArrayView<uint8>& OutTable, TConstArrayView<uint8>& OutDictionary)
{
	// A bare table predates the header
	if (Chunk.Num() < static_cast<int32>(sizeof(uint64)) || FMemory::Memcmp(Chunk.GetData(), &GMaterializationChunkMagic, sizeof(uint64)) != 0)
	{
		OutTable = Chunk;
		OutDictionary = {};

		return true;
	}

	FShaderMaterializationChunkHeader Header;
	FMemoryReaderView Ar(Chunk);
	Ar << Header;

	const uint64 Offset = static_cast<uint64>(Ar.Tell());
	if (Ar.IsError() || Header.Version != GMaterializationChunkVersion || Offset + Header.TableBytes + Header.DictionaryBytes > static_cast<uint64>(Chunk.Num()))
	{
		return false;
	}

	OutTable = Chunk.Slice(static_cast<int32>(Offset), static_cast<int32>(Header.TableBytes));
	OutDictionary = Chunk.Slice(static_cast<int32>(Offset + Header.TableBytes), static_cast<int32>(Header.DictionaryBytes));

	return true;
}

void ShaderMaterializationChunk::PadDictionary(TArray<uint8>& InOutDictionary)
{
	// Oodle wants the dictionary start a whole number of blocks behind the data
	const int32 Padded = FMath::DivideAndRoundUp(InOutDictionary.Num(), OODLELZ_BLOCK_LEN) * OODLELZ_BLOCK_LEN;
	InOutDictionary.InsertZeroed(0, Padded - InOutDictionary.Num());
}

FShaderMaterializationTableRegistry& FShaderMaterializationTableRegistry::Get()
{
	static FShaderMaterializationTableRegistry Instance;
	return Instance;
}

TSharedPtr<FShaderMaterializationTable> FShaderMaterializationTableRegistry::FindOrLoadTable(EShaderPlatform Platform, FIoDispatcher& IoDispatcher)
{
	LLM_SCOPE(ELLMTag::Shaders);
	FScopeLock ScopeLock(&Lock);

	// Check existing tables
	if (TWeakPtr<FShaderMaterializationTable>* Table = Tables.Find(Platform))
	{
		if (TSharedPtr<FShaderMaterializationTable> Pinned = Table->Pin())
		{
			return Pinned;
		}
		
		// Remove dead entry
		Tables.Remove(Platform);
	}

	// Platform may not have a runtime
	IShaderRuntime* Runtime = FShaderRuntimeRegistry::Get().GetRuntime(Platform);
	if (!Runtime)
	{
		return nullptr;
	}

	// Platform may not have a materializer
	IShaderRuntimeMaterializer* Materializer = Runtime->GetMaterializer();
	if (!Materializer)
	{
		return nullptr;
	}

	// No chunk, no table
	FName PlatformName = FDataDrivenShaderPlatformInfo::GetShaderFormat(Platform);
	FIoChunkId MatChunkId = ShaderCodeArchive::GetCanonicalTableChunkId(PlatformName);
	if (!IoDispatcher.DoesChunkExist(MatChunkId))
	{
		UE_LOGF(LogShaderLibrary, Display, "FShaderMaterializationTableRegistry: Canonical table chunk not found for platform %d '%ls'", static_cast<int32>(Platform), *PlatformName.ToString());
		return nullptr;
	}

	// Create request
	FIoBatch   Batch = IoDispatcher.NewBatch();
	FIoRequest Request = Batch.Read(MatChunkId, FIoReadOptions{}, IoDispatcherPriority_Max);

	// Wait for read request
	FEvent* Event = FPlatformProcess::GetSynchEventFromPool();
	Batch.IssueAndTriggerEvent(Event);
	Event->Wait();
	FPlatformProcess::ReturnSynchEventToPool(Event);

	// Any failure is a total failure, there's no way to read shader data without this
	const FIoBuffer& Buffer = Request.GetResultOrDie();

	// Canonical table and group dictionary
	TConstArrayView<uint8> TableData;
	TConstArrayView<uint8> DictionaryData;
	if (!ShaderMaterializationChunk::Read(MakeArrayView(Buffer.Data(), static_cast<int32>(Buffer.DataSize())), TableData, DictionaryData))
	{
		UE_LOGF(LogShaderLibrary, Error, "FShaderMaterializationTableRegistry: Materialization chunk for platform %d '%ls' has an unknown layout", static_cast<int32>(Platform), *PlatformName.ToString());
		return nullptr;
	}

	FMemoryReaderView Ar(TableData);

	// Create table
	TSharedPtr<FShaderMaterializationTable> Table = MakeShared<FShaderMaterializationTable>();
	Table->Materializer = Materializer;
	Table->CanonicalTable = Materializer->CreateCanonicalTable();
	Materializer->Serialize(Table->CanonicalTable, Ar);

	// A table from another engine revision cannot be used
	if (Ar.IsError())
	{
		UE_LOGF(LogShaderLibrary, Error, "FShaderMaterializationTableRegistry: Canonical table for platform %d '%ls' failed to deserialize", static_cast<int32>(Platform), *PlatformName.ToString());
		return nullptr;
	}

	// Dictionary groups decode through the platform's decoder
	if (!DictionaryData.IsEmpty())
	{
		Table->Decoder = MakeUnique<FShaderDictionaryDecoder>();
		Table->Decoder->Initialize(DictionaryData, FMath::Max(1, CVarShaderCodeLibraryDictionaryDecodeSlots.GetValueOnAnyThread()));
	}

	// Keep track
	Tables.Add(Platform, Table);

	UE_LOGF(
		LogShaderLibrary, Display, 
		"FShaderMaterializationTableRegistry: Loaded canonical table for platform %d (%d bytes, %d dictionary bytes)",
		static_cast<int32>(Platform), TableData.Num(), DictionaryData.Num()
	);

	return Table;
}
