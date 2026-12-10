// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Utils/ASDD3D12Utils.h"
#include "D3D12ShaderUtils.h"
#include "Hash/xxhash.h"
#include "ShaderCodeArchive.h"

namespace ASDCore
{
struct FApplicationDesc;
}

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// FSODBEntry  -- A single PSO entry from an SODB, shared between generation and compilation.
//--------------------------------------------------------------------------------------------------

enum class ESODBEntryType : uint8
{
	Compute = 0,
	Graphics = 1,
	Partial = 2
};

// The values salt the partial-program group key; do not renumber.
enum class ESODBPartialProgramType : uint8
{
	Vertex,
	Pixel,
	Mesh
};

/** Shader frequency whose DXIL a partial program of the given type holds. */
inline EShaderFrequency GetPartialProgramFrequency(ESODBPartialProgramType Type)
{
	switch (Type)
	{
	case ESODBPartialProgramType::Pixel:
		return SF_Pixel;
	case ESODBPartialProgramType::Mesh:
		return SF_Mesh;
	default:
		return SF_Vertex;
	}
}

/** Whether the partial program is a pre-rasterization program (vertex or mesh). */
inline bool IsPreRasterPartialProgram(ESODBPartialProgramType Type)
{
	return Type != ESODBPartialProgramType::Pixel;
}

/**
 * Group key hash of a partial program: the source shader hash salted with the partial type and variant, so entries
 * derived from the same shader (e.g. VS and VS ExcludePS) never collide on the 8-byte key.
 */
inline FShaderHash MakePartialKeyHash(const FShaderHash& Hash, ESODBPartialProgramType PartialType, EShaderPipelineUsageFlags Variant)
{
	const uint64 KeySource[3] = { Hash.Hash, static_cast<uint64>(PartialType), static_cast<uint64>(Variant) };
	return FXxHash64::HashBuffer(KeySource, sizeof(KeySource));
}

/** Lowercase name of the partial program type for logs and labels. */
inline const TCHAR* GetPartialProgramTypeName(ESODBPartialProgramType Type)
{
	switch (Type)
	{
	case ESODBPartialProgramType::Pixel:
		return TEXT("pixel");
	case ESODBPartialProgramType::Mesh:
		return TEXT("mesh");
	default:
		return TEXT("vertex");
	}
}

struct FSODBEntry
{
	FSODBEntry() = default;

	/** Construct an entry with Key set from Hash and Version initialized.
	 *  Caller still needs to populate StageDXBC, StreamData, etc. */
	explicit FSODBEntry(const FShaderHash& Hash, uint32 InVersion = 0)
	{
		SetKeyFromHash(Hash);
		Version = InVersion;
	}

	TArray<uint8> Key;           // Opaque PSO key -- 8 bytes (FShaderHash is FXxHash64, stored big-endian via ToByteArray)
	uint32 Version = 0;
	TArray<uint8> StreamData;    // Owns the pipeline state stream memory

	// Entry classification. The values are hashed into the DDC cache key; do not renumber.
	ESODBEntryType EntryType = ESODBEntryType::Compute;

	// Fields only valid for Partial entries
	ESODBPartialProgramType PartialProgramType = ESODBPartialProgramType::Vertex;
	EShaderPipelineUsageFlags PartialProgramVariant = EShaderPipelineUsageFlags::None;	// See ForEachPartialProgramVariant.
	FString PartialProgramName;
	FString PartialExportName;    // Entry point inside the DXIL library (e.g. Main); renamed on export.

	// Per-stage raw DXBC 
	TArray<uint8> StageDXBC[SF_NumStandardFrequencies];

	TArray<uint8> RootSigData;             // Serialized root signature bytes (populated by SQLite read)
	TRefCountPtr<ID3DBlob> RootSigBlob;    // Serialized root signature as ID3DBlob (populated by GenerateSODB)

	// Owned storage for the D3D12_INPUT_ELEMENT_DESC array that the INPUT_LAYOUT subobject in StreamData
	// points into. Must remain alive alongside StreamData for the duration of any D3D12 API call.
	TArray<D3D12_INPUT_ELEMENT_DESC> InputElements;

	// Pointer-free POD struct holding the rest of the graphics state (blend, rasterizer,
	// depth-stencil, RT formats, DSV format, sample desc/mask, primitive topology). Populated
	// for graphics entries only; zeroed for compute. Used by the shared-memory writer to
	// publish state that workers reconstruct into a per-PSO stream on demand.
	FD3D12GraphicsPSOState GraphicsState = {};

	/** Get a D3D12_PIPELINE_STATE_STREAM_DESC pointing into StreamData. */
	D3D12_PIPELINE_STATE_STREAM_DESC GetDesc() const
	{
		D3D12_PIPELINE_STATE_STREAM_DESC Desc = {};
		Desc.SizeInBytes = StreamData.Num();
		Desc.pPipelineStateSubobjectStream = const_cast<uint8*>(StreamData.GetData());
		return Desc;
	}

	/** Set Key from an FShaderHash (8-byte FXxHash64, big-endian byte order via ToByteArray). */
	void SetKeyFromHash(const FShaderHash& Hash)
	{
		uint8 KeyBytes[sizeof(uint64)];
		Hash.ToByteArray(KeyBytes);
		Key.SetNumUninitialized(sizeof(KeyBytes));
		FMemory::Memcpy(Key.GetData(), KeyBytes, sizeof(KeyBytes));
	}

	/** Reconstruct the FShaderHash from the 8-byte Key. Inverse of SetKeyFromHash. */
	FShaderHash GetKeyAsHash() const
	{
		checkf(Key.Num() == sizeof(uint64), TEXT("FSODBEntry::Key must be 8 bytes (got %d)"), Key.Num());
		uint8 KeyBytes[sizeof(uint64)];
		FMemory::Memcpy(KeyBytes, Key.GetData(), sizeof(KeyBytes));
		return FShaderHash::FromByteArray(KeyBytes);
	}
};

//--------------------------------------------------------------------------------------------------
// FSODBGroup
// One per output .sodb file. Collects FSODBEntry instances during PSO collection phases, then
// writes them all in a single batch when WriteSODBFiles is called.
// WantedHashes (from SHK files) defines which compute shaders belong to this group for routing.
// All public methods are thread-safe.
//--------------------------------------------------------------------------------------------------

struct FSODBGroup
{
	FString Name;
	TSet<FShaderHash> WantedHashes;
	TSet<FShaderHash> WrittenHashes;
	FRWLock WrittenLock;
	int32 NumFailed = 0;
	volatile int64 TotalDXILBytes = 0;

	/** Batch-collected entries -- written by WriteSODBFiles. */
	TArray<FSODBEntry> CollectedEntries;
	FCriticalSection EntriesLock;

	/** Check if this group wants the hash. No lock needed -- WantedHashes is immutable after SetupGroups. */
	bool Contains(const FShaderHash& Hash) const;

	/** Dedup the entry's hash, accumulate stats, and add to CollectedEntries. */
	bool AddEntry(FSODBEntry&& Entry);

private:
	/** Returns true if this is the first time we've seen this hash (best-effort under contention). */
	bool DeduplicateAndMark(const FShaderHash& Hash);
};

//--------------------------------------------------------------------------------------------------
// FSODBFactory  -- Loads D3D12Core.dll once, creates ID3D12StateObjectDatabase instances.
// Implementation in SODBFile.cpp.
//--------------------------------------------------------------------------------------------------

class FSODBFactory
{
public:
	~FSODBFactory();

	bool Initialize();
	/** bReadOnly opens with D3D12_STATE_OBJECT_DATABASE_FLAG_READ_ONLY so the runtime cannot
	 *  rewrite the file (e.g. migrate an older schema in place) while it is only being read. */
	ID3D12StateObjectDatabase* CreateDatabase(const FString& Path, bool bReadOnly = false);

private:
	HMODULE D3D12Module = nullptr;
	ID3D12StateObjectDatabaseFactory* Factory = nullptr;
};

//--------------------------------------------------------------------------------------------------
// ESODBOpenMode  -- Whether to open an SODB for reading or writing.
//--------------------------------------------------------------------------------------------------

enum class ESODBOpenMode : uint8
{
	Read,
	Write,
	// Open an existing SODB for insert. Does not delete the file or recreate the schema.
	WriteExisting
};

//--------------------------------------------------------------------------------------------------
// ISODBFile  -- Abstract interface for reading/writing SODB files.
//--------------------------------------------------------------------------------------------------

class ISODBFile
{
public:
	virtual ~ISODBFile() = default;

	/** Open an SODB file for reading or writing. */
	virtual bool Open(const FString& Path, ESODBOpenMode Mode) = 0;

	/** Set application metadata. */
	virtual void SetApplicationDesc(const D3D12_APPLICATION_DESC& AppDesc) = 0;

	/** Write all entries to the SODB. */
	virtual bool WriteEntries(const TArray<FSODBEntry>& Entries) = 0;

	/** Read all entries from the SODB. */
	virtual bool ReadEntries(TArray<FSODBEntry>& OutEntries) = 0;

	/** Commit pending writes and report failure before Close. D3D12 commits in WriteEntries. */
	virtual bool FinalizeWrite()
	{
		return true;
	}

	/** Release the database without committing. Call FinalizeWrite and check its result first.
	 *  Unfinalized SQL writes roll back on normal close/destruction, not after a process crash. */
	virtual void Close() = 0;

	/** Get timing stats in seconds. */
	virtual double GetWriteTimeSeconds() const = 0;
};

//--------------------------------------------------------------------------------------------------
// FD3D12SODBFile  -- Writes/reads via ID3D12StateObjectDatabase API (official).
//--------------------------------------------------------------------------------------------------

class FD3D12SODBFile : public ISODBFile
{
public:
	~FD3D12SODBFile();

	/** Read the stored identity through the D3D12 API without modifying the database. */
	bool ReadApplicationDesc(ASDCore::FApplicationDesc& OutDesc, FString& OutError);

	/** Set the factory to use. Must be called before Open(). */
	void SetFactory(FSODBFactory* InFactory)
	{
		Factory = InFactory;
	}

	virtual bool Open(const FString& Path, ESODBOpenMode Mode) override;
	virtual void SetApplicationDesc(const D3D12_APPLICATION_DESC& AppDesc) override;
	virtual bool WriteEntries(const TArray<FSODBEntry>& Entries) override;
	virtual bool ReadEntries(TArray<FSODBEntry>& OutEntries) override;
	virtual void Close() override;
	virtual double GetWriteTimeSeconds() const override;

private:
	FSODBFactory* Factory = nullptr;
	ID3D12StateObjectDatabase* Database = nullptr;
	FString FilePath;
	volatile int64 WriteCycles = 0;
};

//--------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------

// Full 0..N-1 UBA batch split written once per unique SODBPath and shared across adapter jobs.
// Batches[i] contains the global SODB indices in batch_i.sodb.
// The owner must keep the split and its files alive until all consuming tasks complete.
struct FSharedSODBSplit
{
	FString Dir;
	TArray<TArray<int32>> Batches;
};

// Write the full 0..N-1 split under ParentDir. The caller owns cleanup after all consumers drain.
bool WriteSharedSODBSplit(
	const FString& ParentDir,
	const TArray<FSODBEntry>& SODBEntries,
	int32 BatchSize,
	FSharedSODBSplit& OutSplit);

/** Read PSO entries from an SODB via direct SQLite. Compressed SODBs are decompressed in
 *  place first; idempotent across re-runs. */
bool ReadSODBEntries(const FString& SODBPath, TArray<FSODBEntry>& OutEntries);
/** Create an empty SODB at Path through the D3D12 runtime, so the schema, user_version and
 *  application_id always match the runtime that later parses the file. The file must not exist. */
bool CreateEmptySODB(const FString& Path);

/** Write a subset of SODB entries (by index) to an SODB file.
 *  Uses SQLite directly. Opens the file, writes the selected entries, and closes.
 *  OpenMode Write (default) recreates the file. WriteExisting inserts into a copied template. */
bool WriteSODBEntries(const FString& Path, const TArray<FSODBEntry>& Entries, TConstArrayView<int32> Indices, bool bCompressed = false, ESODBOpenMode OpenMode = ESODBOpenMode::Write);

/** Verify that every shader subobject in Entry.StreamData has pShaderBytecode pointing into
 *  the matching Entry.StageDXBC[stage] buffer. Compiled out in shipping (DO_CHECK).
 *  Use to catch lifetime bugs where the stream was built referencing buffers other than the entry's. */
void CheckEntryStreamPointers(const FSODBEntry& Entry);

/** Build the StreamData for a compute FSODBEntry. */
void BuildComputeEntryStream(FSODBEntry& Entry, ID3DBlob* RootSigBlob);

/** Build the StreamData for a graphics FSODBEntry. */
bool BuildGraphicsEntryStream(FSODBEntry& Entry, ID3DBlob* RootSigBlob);


} // namespace ASDTool