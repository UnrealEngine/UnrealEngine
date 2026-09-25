// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include <cstdint>
#include <cstdlib>  // malloc/free
#include <cstring>  // strlen/memcpy

#include "PippenCommon.h"

static constexpr uint16_t PIPM_MAGIC = 0xf0c5U;

#if defined(_MSC_VER)
#include <string.h>
inline int PippenStricmp(const char* A, const char* B) { return _stricmp(A, B); }
#define PIPPEN_TRAP() (__debugbreak())
#else
#include <strings.h>
inline int PippenStricmp(const char* A, const char* B) { return strcasecmp(A, B); }
#define PIPPEN_TRAP() (__builtin_trap())
#endif

inline void PippenNormalizeSlashes(char* Str, size_t Len)
{
	for (size_t i = 0; i < Len; i++)
	{
		if (Str[i] == '\\')
		{
			Str[i] = '/';
		}
	}
}

// Library-side min/max.
template <typename T>
inline constexpr T PippenMin(T A, T B)
{
	return B < A ? B : A;
}

template <typename T>
inline constexpr T PippenMax(T A, T B)
{
	return A < B ? B : A;
}

// Owns malloc'd, forward-slash-normalized copies of a caller-supplied file
// list.
struct NormalizedFileList
{
	const char** List = nullptr;
	uint32_t     Count = 0;

	NormalizedFileList() = default;
	NormalizedFileList(const NormalizedFileList&) = delete;
	NormalizedFileList& operator=(const NormalizedFileList&) = delete;

	~NormalizedFileList()
	{
		if (List)
		{
			for (uint32_t i = 0; i < Count; i++)
			{
				free((void*)List[i]);
			}
			free((void*)List);
		}
	}
};

// Populate Out with forward-slash-normalized copies of In[0..Count). If In is
// null/empty, Out is left empty (List == nullptr) so callers fall back to the
// original list.
inline void PippenBuildNormalizedFileList(NormalizedFileList& Out, const char* const* In, uint32_t Count)
{
	if (In == nullptr || Count == 0)
	{
		return;
	}

	// Only allocate if at least one name actually contains a backslash. In the
	// common case (already forward-slash, or no separators) we leave Out empty
	// and the caller keeps using the original list -- no copies made.
	bool NeedsNormalize = false;
	for (uint32_t i = 0; i < Count; i++)
	{
		if (strchr(In[i], '\\') != nullptr)
		{
			NeedsNormalize = true;
			break;
		}
	}
	if (!NeedsNormalize)
	{
		return;
	}

	Out.List = (const char**)malloc(sizeof(const char*) * Count);
	Out.Count = Count;
	for (uint32_t i = 0; i < Count; i++)
	{
		const size_t Len = strlen(In[i]);
		char* Copy = (char*)malloc(Len + 1);
		memcpy(Copy, In[i], Len + 1);
		PippenNormalizeSlashes(Copy, Len);
		Out.List[i] = Copy;
	}
}

inline bool PippenHALFunctionsAreValid(const PippenHALFunctions* HAL)
{
	// LogFn is optional.
	return HAL != nullptr &&
		HAL->WaitOnAddressFn != nullptr &&
		HAL->WakeByAddressFn != nullptr &&
		HAL->CreateThreadFn != nullptr &&
		HAL->JoinThreadFn != nullptr &&
		HAL->FastWallClockFn != nullptr &&
		HAL->ToMsFn != nullptr &&
		HAL->FileOpenFn != nullptr &&
		HAL->FileDeleteFn != nullptr &&
		HAL->FileCloseFn != nullptr &&
		HAL->FileSizeFn != nullptr &&
		HAL->FileReadAtFn != nullptr &&
		HAL->FileWriteAtFn != nullptr &&
		HAL->FileTruncateFn != nullptr;
}

typedef enum PippenMetadataFlags
{
	PippenMetadataFlag_None = 0x0,
	PippenMetadataFlag_Encrypted = 0x1,
	PippenMetadataFlag_Repair = 0x2
} EPippenMetadataFlags;

/*
	This is always the first thing in a pip file and it can be cast to this structure directly
	to look up basic patch information without needing to decrypt.
*/
struct PippenMetadataHeader
{
	uint32_t Magic;
	uint16_t Version;
	uint8_t Flags;
	uint8_t PADDING;

	// This is unencrypted so that users can work with the files without a key, and is the same
	// as the value in the metadata.
	uint16_t PayloadFileCount;

	uint16_t PADDING2;

	// Size of the read necessary for the header meta information and decompressed size.
	uint32_t CompressedHeaderSize;
	uint32_t UncompressedHeaderSize;

	// Metadata Encryption Nonce. If encryption is disabled a hash is stuffed in here for consistency checking.
	uint32_t GcmIV[3];
	uint32_t GcmAuthTag[4];
};

struct PippenMetadata
{
	// Number of bytes for the interned filename strings.
	uint32_t FilenameStringsLen;

	// Number of files into which we split the patch data
	uint16_t PayloadFileCount;

	// This is primarily used to ensure we successfully decrypted the meta.
	uint16_t Magic = PIPM_MAGIC;

	// The number of independently compressed/encrypted payload chunks we have containing the patch data.
	// These are placed into payload files.
	uint32_t PatchDataChunkCount;

	// The number of actual output files we're writing.
	uint32_t NumFiles;

	// The byte size of each segment we patch. Consumers validate that it is nonzero and fits in an int32.
	uint32_t SectionSize;

	uint32_t NumExportCounts;
	uint32_t NumImportCounts;
	uint32_t ImportTypeLen;
	uint32_t ImportBytesLen;
	uint32_t TotalExports;

};

enum class EPatchInPlaceFileFlags : uint8_t
{
	None = 0,
	Deleting = 0x1
	// \todo executable bit? Other attribute bits?
};

namespace EMatchSource
{
	enum EMatchSourceType
	{
		InstalledData,
		NewData,
		Memset,
		LZ,
		MatchSourceCOUNT
	};
}

struct PippenFileInfo
{
	uint32_t FileNameStringTableIndex;
	uint32_t SectionCount;

	uint64_t NewFileSize; // used to derive the numbers of sections in the file and is the size after we're done
	uint64_t OldFileSize; // used to derive the numbers of sections in the file and is the size before we start.

	EPatchInPlaceFileFlags Flags = EPatchInPlaceFileFlags::None;
	uint8_t ImportsByteWidth;
	uint8_t ExportsByteWidth;
	uint8_t SizeBytesPerEntry;
	uint8_t SourceOffsetBytesPerEntry;
	uint8_t SourceIndexBytesPerEntry;
	uint8_t LZSizeBytesPerEntry;
	uint8_t PADDING = 0;
};

struct PippenPatchDataChunkMetadata
{
	uint32_t CompressedSize;
	uint32_t UncompressedSize;
	uint32_t ImportsInThisChunk;
	uint32_t GcmIV[3];
	uint32_t GcmAuthTag[4];
};

struct FPippenSectionMetadata
{
	uint32_t OldHashXx64Low, OldHashXx64High;
	uint32_t NewHashXx64Low, NewHashXx64High;
	uint32_t ByteStreamLength;

	struct FExport
	{
		uint32_t OffsetInSection=0;
		uint32_t Size=0;
	};
};

struct PippenMatch
{
	uint32_t FileIndex = 0;
	uint32_t MatchSize = 0;
	uint64_t SourceFileOffset = 0;	
	uint8_t MatchSource;
};

struct PippenFileMatches
{
	// Index into PippenPatchMatches::FileNameTable
	uint32_t FileNameStringTableIndex = 0;
	uint32_t FileIndex = 0;

	// If true, there is no new file - this file only exists in the input directory
	// as a source of data for patching.
	bool Deleting = false;

	// These are in order to assemble the file and must accumulate to the entire output file.
	// If all of the data is new, this could be a single match with EMatchSource::NewData, with the 
	// source file being the output file name and the file offset being 0, and the size being the file size.
	PippenMatch* Matches = nullptr; 
	size_t MatchCount = 0;

	// These are the section hashes for the file. Every SectionSize of the file needs an entry to be valid.
	uint64_t* OldFileHashes = nullptr;
	uint32_t OldFileHashCount = 0;
	uint64_t OldFileSize = 0;
	uint64_t* NewFileHashes = nullptr;
	uint32_t NewFileHashCount = 0;
	uint64_t NewFileSize = 0;

	~PippenFileMatches()
	{
		delete [] OldFileHashes;
		delete [] NewFileHashes;
		delete [] Matches;
	}
};

struct PippenPatchMatches
{
	// The filenames we are working with so we can index into it, each are null terminated.
	char* FileNameTable = nullptr;
	uint32_t FileNameTableLen = 0;
	
	PippenFileMatches* FileMatches = nullptr;
	uint32_t FileMatchesCount = 0;

	// Total amount of in place bytes reported by the matchfinder. This is only used for reporting
	// how many in place opportunities we lose due to the section size.
	uint64_t InPlaceBytes = 0;

	~PippenPatchMatches()
	{
		delete [] FileMatches;
		delete [] FileNameTable;
	}
};


#if defined(_MSC_VER)

#include <intrin.h>

inline uint8_t AtomicLoadAcquire8(volatile uint8_t* Atomic)
{
	#ifdef _M_ARM64
	return __ldar8(Atomic);
	#else
	_ReadWriteBarrier();
	uint8_t val = __iso_volatile_load8((char*)Atomic);
	_ReadWriteBarrier();
	return val;
	#endif
}
inline uint32_t AtomicLoadAcquire32(volatile uint32_t* Atomic)
{
	#ifdef _M_ARM64
	return __ldar32(Atomic);
	#else
	_ReadWriteBarrier();
	uint32_t val = __iso_volatile_load32((int32_t*)Atomic);
	_ReadWriteBarrier();
	return val;
	#endif
}
inline uint64_t AtomicLoadAcquire64(volatile uint64_t* Atomic)
{
	#ifdef _M_ARM64
	return __ldar64(Atomic);
	#else
	_ReadWriteBarrier();
	uint64_t val = __iso_volatile_load64((int64_t*)Atomic);
	_ReadWriteBarrier();
	return val;
	#endif
}
inline uint8_t AtomicStoreRelease8(volatile uint8_t* Atomic, uint8_t Value)
{
	#ifdef _M_ARM64
	return _InterlockedExchange8((char*)Atomic, Value);
	#else
	return _InterlockedExchange8((char*)Atomic, Value);
	#endif
}
inline void AtomicStoreRelease32(volatile uint32_t* Atomic, uint32_t Value)
{
	#ifdef _M_ARM64
	__stlr32(Atomic, Value);
	#else
	_ReadWriteBarrier();
	__iso_volatile_store32((int32_t*)Atomic, Value);
	_ReadWriteBarrier();
	#endif
}
inline void AtomicStoreRelease64(volatile uint64_t* Atomic, uint64_t Value)
{
	#ifdef _M_ARM64
	__stlr64(Atomic, Value);
	#else
	_ReadWriteBarrier();
	__iso_volatile_store64((int64_t*)Atomic, Value);
	_ReadWriteBarrier();
	#endif
}

// Returns previous value
inline uint32_t AtomicAdd32(volatile uint32_t* Atomic, int32_t Value)
{
	return _interlockedadd((volatile long*)Atomic, (long)Value) - Value;
}
inline uint64_t AtomicAdd64(volatile uint64_t* Atomic, int64_t Value)
{
	return _interlockedadd64((volatile __int64*)Atomic, (int64_t)Value) - Value;
}

inline bool AtomicCAS32(volatile uint32_t* Dest, uint32_t Expected, uint32_t Desired) 
{
	return _InterlockedCompareExchange((volatile long*)Dest, (long)Desired, (long)Expected) == Expected;
}

#elif defined(__clang__) || defined(__GNUC__)


inline uint8_t AtomicLoadAcquire8(volatile uint8_t* Atomic)
{
	return __atomic_load_n(Atomic, __ATOMIC_ACQUIRE);
}
inline uint32_t AtomicLoadAcquire32(volatile uint32_t* Atomic)
{
	return __atomic_load_n(Atomic, __ATOMIC_ACQUIRE);
}
inline uint64_t AtomicLoadAcquire64(volatile uint64_t* Atomic)
{
	return __atomic_load_n(Atomic, __ATOMIC_ACQUIRE);
}
// Returns the previous value
inline uint8_t AtomicStoreRelease8(volatile uint8_t* Atomic, uint8_t Value)
{
	return __atomic_exchange_n(Atomic, Value, __ATOMIC_ACQ_REL);
}
inline void AtomicStoreRelease32(volatile uint32_t* Atomic, uint32_t Value)
{
	__atomic_store_n(Atomic, Value, __ATOMIC_RELEASE);
}
inline void AtomicStoreRelease64(volatile uint64_t* Atomic, uint64_t Value)
{
	__atomic_store_n(Atomic, Value, __ATOMIC_RELEASE);
}

// Returns previous value 
inline uint32_t AtomicAdd32(volatile uint32_t* Atomic, int32_t Value)
{
	return __atomic_fetch_add(Atomic, (uint32_t)Value, __ATOMIC_ACQ_REL);
}
inline uint64_t AtomicAdd64(volatile uint64_t* Atomic, int64_t Value)
{
	return __atomic_fetch_add(Atomic, (uint64_t)Value, __ATOMIC_ACQ_REL);
}

inline bool AtomicCAS32(volatile uint32_t* dest, uint32_t expected, uint32_t desired)
{
	return __atomic_compare_exchange_n(dest, &expected, desired,
		/*weak=*/false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

#else
#error "No atomic CAS intrinsic available for this compiler"
#endif


// Wrap atomic variables so we don't accidentally access them unprotected.
struct Atomic8
{
	uint8_t Value = 0;
	uint8_t Load() { return AtomicLoadAcquire8(&Value); }
	uint8_t Store(uint8_t NewValue) { return AtomicStoreRelease8(&Value, NewValue); }
};
struct Atomic32
{
	uint32_t Value = 0;
	uint32_t Load() { return AtomicLoadAcquire32(&Value); }
	void Store(uint32_t NewValue) { AtomicStoreRelease32(&Value, NewValue); }
	uint32_t Add(int32_t Amount) { return AtomicAdd32(&Value, Amount); }
};
struct Atomic64
{
	uint64_t Value = 0;
	uint64_t Load() { return AtomicLoadAcquire64(&Value); }
	void Store(uint64_t NewValue) { AtomicStoreRelease64(&Value, NewValue); }
	uint64_t Add(int64_t Amount) { return AtomicAdd64(&Value, Amount); }
};



template <class T>
class PODVector
{
public:
	uint32_t Count, AllocCount;
	T* Data;
	static constexpr uint32_t MinAllocBytes = 256;
	static constexpr uint32_t MinAllocCount = (MinAllocBytes + sizeof(T) - 1) / sizeof(T);

	PODVector()
	{
		Init();
	}

	void Init()
	{
		memset(this, 0, sizeof(PODVector));
	}
	void Destroy()
	{
		free(Data);
		Data = 0;
		Count = 0;
		AllocCount = 0;
	}
	void PopBack()
	{
		Count--;
	}

	T* End()
	{
		return Data + Count;
	}

	void PushBackDirect(const T& Value)
	{
		T* Dest = PushBackZeroed();
		*Dest = Value;
	}

	void RemoveAtItem(T* Item)
	{
		RemoveAtIndex((uint32_t)(Item - Data));
	}
	void RemoveAtIndex(uint32_t Index)
	{
		memmove(Data + Index, Data + Index + 1, sizeof(T)*(Count - (Index + 1)));
		Count--;
	}

	T* InsertZeroed(uint32_t Index)
	{
		if (Index > Count)
		{
			PIPPEN_TRAP();
			return nullptr;
		}

		uint32_t NewCount = Count+1;
		if (NewCount > AllocCount)
		{
			uint32_t NewAllocCount = AllocCount * 2;
			if (NewAllocCount < MinAllocCount)
			{
				NewAllocCount = MinAllocCount;
			}
			T* NewData = (T*)malloc(sizeof(T) * NewAllocCount);
			memcpy(NewData, Data, Count * sizeof(T));
			free(Data);
			AllocCount = NewAllocCount;
			Data = NewData;
		}

		memmove(Data + Index + 1, Data + Index, sizeof(T) * (Count - Index));
		memset(Data + Index, 0, sizeof(T));
		Count++;
		return Data + Index;
	}

	T* PushFrontZeroed()
	{
		uint32_t NewCount = Count+1;
		if (NewCount > AllocCount)
		{
			uint32_t NewAllocCount = AllocCount * 2;
			if (NewAllocCount < MinAllocCount)
			{
				NewAllocCount = MinAllocCount;
			}
			T* NewData = (T*)malloc(sizeof(T) * NewAllocCount);

			// If we're reallocating, might as well copy with space for the insertion
			memcpy(NewData + 1, Data, Count * sizeof(T));
			free(Data);

			AllocCount = NewAllocCount;
			Data = NewData;

			memset(Data, 0, sizeof(T));
			Count++;
			return Data;
		}

		memmove(Data + 1, Data, sizeof(T) * Count);
		memset(Data, 0, sizeof(T));
		Count++;
		return Data;
	}

	T* PushBackZeroed()
	{
		return InsertZeroed(Count);
	}
};

static constexpr uint32_t PIPH_MAGIC = 'PIPH';

// This is the bitstream version - changing this means we can't read older patches. Generally
// we'll want to increment PIPPEN_HEADER_LIB_VERSION which represents the code version.
static constexpr uint16_t CurrentMetadataVersion = 2;


struct PippenGeneratePatchParameters;

bool PippenGenerateMatches(const PippenGeneratePatchParameters* Parameters, PippenPatchMatches& OutMatches);

struct ImportStreamState
{
	uint32_t ImportSize = 0;
	uint32_t ImportType = 0;
	uint64_t SourceFileOffset = 0;
	uint32_t SourceFileIndex = 0;
	uint32_t LZOldSize = 0;
	uint32_t LZNewSize = 0;
	uint8_t MemsetValue = 0;
};

struct PippenBitReader
{
	uint8_t Reservoir=0;
	uint8_t ReservoirLen=0;
	const uint8_t* ByteStream = nullptr;

};
static uint8_t Read2Bits(PippenBitReader* Reader)
{
	uint8_t Bits = 0;
	if (Reader->ReservoirLen >= 2)
	{
		Bits = Reader->Reservoir & 0x3;
		Reader->Reservoir >>= 2;
		Reader->ReservoirLen -= 2;
	}
	else
	{
		Bits = Reader->ByteStream[0] & 0x3;
		Reader->ReservoirLen = 6;
		Reader->Reservoir = (Reader->ByteStream[0] >> 2);
		Reader->ByteStream++;
	}
	return Bits;
}

static uint32_t MakeMask32(uint8_t Bytes)
{
	switch (Bytes)
	{
	case 1: return 0xffu;
	case 2: return 0xffffu;
	case 3: return 0xffffffu;
	case 4: return 0xffffffffu;
	}
	return 0;
}
static uint64_t MakeMask64(uint8_t Bytes)
{
	switch (Bytes)
	{
	case 1: return 0xffull; 
	case 2: return 0xffffull;
	case 3: return 0xffffffull;
	case 4: return 0xffffffffull;
	case 5: return 0xffffffffffull;
	case 6: return 0xffffffffffffull;
	case 7: return 0xffffffffffffffull;
	case 8: return 0xffffffffffffffffull;
	}
	return 0;
}


struct PippenImportStreamReader
{
	uint8_t SizeBytesPerEntry = 0;
	uint8_t SourceIndexBytesPerEntry = 0;
	uint8_t SourceOffsetBytesPerEntry = 0;
	uint8_t LZSizeBytesPerEntry = 0;
	uint32_t SizeMask = 0;
	uint64_t SourceOffsetMask = 0;
	uint32_t SourceIndexMask = 0;
	uint32_t LZSizeMask = 0;
	const uint8_t* ByteStream = nullptr;
};

static void InitImportStream(const PippenFileInfo* FileInfo, const uint8_t* ByteStream, PippenImportStreamReader* OutReader)
{
	OutReader->ByteStream = ByteStream;
	OutReader->SizeBytesPerEntry = FileInfo->SizeBytesPerEntry;
	OutReader->SizeMask = MakeMask32(FileInfo->SizeBytesPerEntry);
	OutReader->LZSizeBytesPerEntry = FileInfo->LZSizeBytesPerEntry;
	OutReader->LZSizeMask = MakeMask32(FileInfo->LZSizeBytesPerEntry);
	OutReader->SourceIndexBytesPerEntry = FileInfo->SourceIndexBytesPerEntry;
	OutReader->SourceIndexMask = MakeMask32(FileInfo->SourceIndexBytesPerEntry);
	OutReader->SourceOffsetBytesPerEntry = FileInfo->SourceOffsetBytesPerEntry;
	OutReader->SourceOffsetMask = MakeMask64(FileInfo->SourceOffsetBytesPerEntry);
}


static void ReadImportStream(PippenBitReader* TypeReader, PippenImportStreamReader* StreamReader, ImportStreamState* OutState)
{
	OutState->ImportType = Read2Bits(TypeReader);

	memcpy(&OutState->ImportSize, StreamReader->ByteStream, 4);
	StreamReader->ByteStream += StreamReader->SizeBytesPerEntry;
	OutState->ImportSize &= StreamReader->SizeMask;

	if (OutState->ImportType == EMatchSource::Memset)
	{
		OutState->MemsetValue = *StreamReader->ByteStream;
		StreamReader->ByteStream++;
	}
	if (OutState->ImportType == EMatchSource::InstalledData ||
		OutState->ImportType == EMatchSource::LZ)
	{
		memcpy(&OutState->SourceFileIndex, StreamReader->ByteStream, 4);
		StreamReader->ByteStream += StreamReader->SourceIndexBytesPerEntry;
		OutState->SourceFileIndex &= StreamReader->SourceIndexMask;

		memcpy(&OutState->SourceFileOffset, StreamReader->ByteStream, 8);
		StreamReader->ByteStream += StreamReader->SourceOffsetBytesPerEntry;
		OutState->SourceFileOffset &= StreamReader->SourceOffsetMask;
	}
	if (OutState->ImportType == EMatchSource::LZ)
	{
		memcpy(&OutState->LZOldSize, StreamReader->ByteStream, 4);
		StreamReader->ByteStream += StreamReader->LZSizeBytesPerEntry;
		OutState->LZOldSize &= StreamReader->LZSizeMask;

		memcpy(&OutState->LZNewSize, StreamReader->ByteStream, 4);
		StreamReader->ByteStream += StreamReader->LZSizeBytesPerEntry;
		OutState->LZNewSize &= StreamReader->LZSizeMask;
	}
}
