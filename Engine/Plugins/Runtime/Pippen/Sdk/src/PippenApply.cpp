// Copyright Epic Games, Inc. All Rights Reserved.

#include "Pippen.h"
#include "PippenInternal.h"

#include <openssl/evp.h>
#include <openssl/ossl_typ.h>
#include <openssl/rand.h>
#include <openssl/err.h>
#include <openssl/opensslv.h>

#include "oodle2.h"
#include "oodle2base.h"

#include "rad_tm.h"

// UE's Engine/Source/ThirdParty/xxhash/xxhash.h is patched to reference UE's
// PGO warning-control macros, normally provided by the engine's
// PlatformCompilerPreSetup headers. We include xxhash standalone (no UE core),
// so supply them as no-ops when they aren't already defined; the #ifndef guards
// leave the engine's own definitions intact in a real UE build.
#ifndef PGO_LINK_DISABLE_WARNINGS
#define PGO_LINK_DISABLE_WARNINGS
#endif
#ifndef PGO_LINK_ENABLE_WARNINGS
#define PGO_LINK_ENABLE_WARNINGS
#endif

#define XXH_INLINE_ALL
// Neither XXH_NAMESPACE nor XXH_NO_STREAM: XXH_INLINE_ALL already gives every
// xxhash symbol internal linkage (static inline), so nothing clashes across
// translation units. Stock xxhash -- e.g. the engine's
// Engine/Source/ThirdParty/xxhash (currently 0.8.0) -- hard-#errors on the
// XXH_INLINE_ALL + XXH_NAMESPACE combination, and its pre-0.8.2 vintage does
// not support XXH_NO_STREAM. pippen uses only the one-shot XXH3 API, so the
// unused streaming functions compile as inline and drop out at link.
#include <xxhash.h>

#define STB_SPRINTF_MIN 512
#define STB_SPRINTF_IMPLEMENTATION
#define STB_SPRINTF_DECORATE(name) stbapply_##name
#include "stb_sprintf.h"

uint32_t PippenApplyGetVersion()
{
	return PIPPEN_HEADER_LIB_VERSION;
}

static constexpr int64_t DivideAndRoundUp(int64_t Dividend, int64_t Divisor)
{
	return (Dividend + Divisor - 1) / Divisor;
}
static constexpr uint64_t DivideAndRoundUp(uint64_t Dividend, uint64_t Divisor)
{
	return (Dividend + Divisor - 1) / Divisor;
}


static void DefaultLogFn(const char* LogString, void*)
{
	printf("%s\n", LogString);
}


static PippenHALFunctions HAL = {};

void PippenApplySetHALFunctions(const PippenHALFunctions* InHAL)
{
	// Refuse to install an incomplete table -- every other entry point
	// validates the module HAL and fails fast, so rejecting here means a
	// partially-filled table is caught at the first real call.
	if (!PippenHALFunctionsAreValid(InHAL))
	{
		return;
	}
	if (InHAL)
	{
		HAL = *InHAL;
		if (HAL.LogFn == nullptr)
		{
			HAL.LogFn = DefaultLogFn;
		}
	}
}

struct ReportContext
{
	void* LogContextPtr;
};

static char* DirectPrintf(char const * buf, void * user, int len )
{
	ReportContext* C = (ReportContext*)user;

	// We know we can do this because we allocate 1 extra than we pass to stb_printf.
	((char*)buf)[len] = 0;

	HAL.LogFn(buf, C->LogContextPtr);
	return (char*)buf;
}

static void Report(void* LogContextPtr, char const* Format, ...)
{
	ReportContext C;
	C.LogContextPtr = LogContextPtr;

	// We put 1 extra here so we know we can nul terminate before we printf
	char LocalPrintf[STB_SPRINTF_MIN + 1];

	va_list va;
	va_start(va, Format);
	stbapply_vsprintfcb(DirectPrintf, &C, LocalPrintf, Format, va);
	va_end(va);
}

static uint64_t PippenApplyXxHashBuffer(const uint8_t* Buffer, size_t Count)
{
	return XXH3_64bits(Buffer, Count);
}

/*
static char* TmMemory = 0;
uint32_t PippenOpenTelemetryFile(const char* FileName)
{
	#if  defined(__ANDROID__)
	tmLoadLibrary(TM_LOAD_RELEASE_LIBRARY);
	#endif

	tmSetMaxThreadCount(256);

	tm_int32 BufferSize = 64 * 1024 * 1024;
	TmMemory = (char*)malloc(BufferSize);

	uint32_t ReturnCode = 0;

	tm_error Error = tmInitialize(BufferSize, TmMemory);
	if (Error != TM_OK)
	{
		ReturnCode = (1 << 29) | Error;
	}

	if (Error == TM_OK)
	{
		Error = tmOpen(0, "Pippen", __DATE__ " " __TIME__, FileName, TMCT_FILE, 4719, 0, 100);
	}
	if (Error != TM_OK)
	{
		ReturnCode = (2 << 29) | Error;
	}

	if (Error == TM_OK)
	{
		PippenEnableTelemetry(TM_API_PTR);

		tmThreadName(0, 0, "Main Thread");
		tmTrackOrder(0, 0, 1);
	}

	return ReturnCode;
}

void PippenCloseTelemetryFile()
{
	tmClose(0);
	tmShutdown();

	free(TmMemory);
}
*/


// We want to accept 64 bit because we use this to cap to a number thats <32 bits and we don't want the larger # to get truncd.
static int32_t MinInt32(int64_t a, int64_t b) { return a < b ? (int32_t)a : (int32_t)b; }
static int32_t MaxInt32(int32_t a, int32_t b) { return a > b ? a : b; }
static uint64_t MaxUInt64(uint64_t a, uint64_t b) { return a > b ? a : b; }

template <class T>
static T* MallocZ()
{
	void* Memory = malloc(sizeof(T));
	memset(Memory, 0, sizeof(T));
	return (T*)Memory;
}

template <class T>
static T* MallocZArray(uint64_t Len)
{
	void* Memory = malloc(sizeof(T) * Len);
	memset(Memory, 0, sizeof(T) * Len);
	return (T*)Memory;
}

// When we encounter something that should have been checked by the integrity 
// hashing then we either just have a badly created file or we have scribblers.
// Whatever it is, we can't do anything about it and we're done.
static void crash(const char* reason)
{
	fprintf(stderr, "%s", reason);
	PIPPEN_TRAP();
}


struct AddressMutex
{
private:
	uint32_t IsLocked = 0;
public:
	void Lock()
	{
		for (;;)
		{
			// Can we take the mutex instantly.
			if (AtomicCAS32(&IsLocked, 0, 1))
			{
				return;
			}

			// Nope, we have to wait for someone else to release it.
			// We expect it to be locked (1), so we pass it for the comparison value.
			// This might return immediately if the mutex was released after the CAS was
			// evaluated above, then we try and take it back.
			HAL.WaitOnAddressFn(&IsLocked, 1, ~0U);
		}
	}
	void Unlock()
	{
		// Mark as unlocked
		if (AtomicLoadAcquire32(&IsLocked) != 1)
		{
			crash("unlocking free mutex");
		}

		AtomicStoreRelease32(&IsLocked, 0);

		// Wake up anyone who is waiting on us.
		HAL.WakeByAddressFn(&IsLocked, false);
	}
};

static char* AllocatePayloadBaseFileName(const char* PatchFileName)
{
	size_t Len = strlen(PatchFileName);
	if (Len == 0)
	{
		return nullptr;
	}

	size_t DotLocation = Len-1;
	for (;;)
	{
		if (PatchFileName[DotLocation] == '.')
		{
			break;
		}
		if (DotLocation == 0)
		{
			DotLocation = (size_t)-1;
			break;
		}
		DotLocation--;
	}

	// The dot might not be an extension so check if it's in the last folder.
	size_t LastFolderLocation = Len-1;
	for (;;)
	{
		if (PatchFileName[LastFolderLocation] == '/' ||
			PatchFileName[LastFolderLocation] == '\\')
		{
			break;
		}
		if (LastFolderLocation == 0)
		{
			LastFolderLocation = (size_t)-1;
			break;
		}
		LastFolderLocation--;
	}

	if (DotLocation != (size_t)-1 &&
		LastFolderLocation != (size_t)-1 &&
		LastFolderLocation > DotLocation)
	{
		// The dot is part of a path, so ignore it.
		DotLocation = (size_t)-1;
	}

	if (DotLocation == (size_t)-1)
	{
		// Use the whole filename
		DotLocation = Len;
	}

	char* Ret = (char*)malloc(DotLocation + 1);
	memcpy(Ret, PatchFileName, DotLocation);
	Ret[DotLocation] = 0;
	return Ret;
}

static char* Strdup(const char* String)
{
	size_t Len = strlen(String) + 1;
	char* S = (char*)malloc(Len);
	memcpy(S, String, Len);
	return S;
}

static char* AllocatePatchFileName(char const* InstallDirectory, char const* RelativePatchFileName)
{
	int AllocateLen = stbapply_snprintf(0, 0, "%s/%s", InstallDirectory, RelativePatchFileName);
	char* PatchFileName = (char*)malloc(AllocateLen + 1);
	stbapply_snprintf(PatchFileName, AllocateLen + 1, "%s/%s", InstallDirectory, RelativePatchFileName);
	return PatchFileName;
}

static char* AllocatePayloadFileName(const char* PayloadBaseFileName, uint32_t PayloadFileIndex)
{
	int AllocateLen = stbapply_snprintf(0, 0, "%s.%d.pippayload", PayloadBaseFileName, PayloadFileIndex);
	char* PayloadFileName = (char*)malloc(AllocateLen + 1);
	stbapply_snprintf(PayloadFileName, AllocateLen + 1, "%s.%d.pippayload", PayloadBaseFileName, PayloadFileIndex);
	return PayloadFileName;
}
	
struct ExportCacheEntry
{
	// Keys
	uint64_t FileOffset;
	uint32_t FromFile;
	uint32_t Size;

	// Values
	int32_t RefCount = 0;
	uint8_t WasImported = 0;
	uint8_t Taken = 0;
	int8_t PADDING[2] = {};
	void* Buffer = nullptr;
};

class ExportCacheHashTable
{
	ExportCacheEntry* Table = nullptr;
	uint32_t AllocMask = 0;
	uint32_t Count = 0;

	static uint64_t HashKey(uint64_t FileOffset, uint32_t FileIndex, uint32_t Size)
	{
		uint32_t HashBuffer[4];
		HashBuffer[0] = (uint32_t)FileOffset;
		HashBuffer[1] = (uint32_t)(FileOffset >> 32);
		HashBuffer[2] = FileIndex;
		HashBuffer[3] = Size;

		return XXH3_64bits(HashBuffer, sizeof(HashBuffer));
	}

	// Mask is always 1s in the lower bits, so the count is just the +1 which ends up a power of two.
	static uint32_t CountFromMask(uint32_t Mask) { return Mask + 1; }

	static ExportCacheEntry* InternalAdd(ExportCacheEntry* Table, uint32_t AllocMask, uint64_t FileOffset, uint32_t FileIndex, uint32_t Size)
	{
		uint64_t Hash = HashKey(FileOffset, FileIndex, Size);

		uint32_t Bucket = Hash & AllocMask;

		uint32_t Distance = 0;
		for (;;)
		{
			if (Table[Bucket].Taken == 0)
			{
				memset(Table + Bucket, 0, sizeof(ExportCacheEntry));
				Table[Bucket].FileOffset = FileOffset;
				Table[Bucket].FromFile = FileIndex;
				Table[Bucket].Size = Size;
				Table[Bucket].Taken = 1;
				return Table + Bucket;
			}

			Bucket++;
			if (Bucket >= CountFromMask(AllocMask))
				Bucket = 0;
			Distance++;
		}

		// Since we are required to have at least 1 empty due to the 80% rule, we know we'll find a slot eventually.
	}

	public:
	uint32_t Size() { return Count; }
	void Destroy()
	{
		free(Table);
	}

	ExportCacheEntry* First()
	{
		if (!Count)
			return nullptr;

		for (uint32_t i = 0; i < CountFromMask(AllocMask); i++)
		{
			if (Table[i].Taken)
			{
				return Table + i;
			}
		}

		return nullptr;
	}
	ExportCacheEntry* Next(ExportCacheEntry* Previous)
	{
		uint32_t i = (uint32_t)(Previous - Table) + 1;
		for (; i < CountFromMask(AllocMask); i++)
		{
			if (Table[i].Taken)
			{
				return Table + i;
			}
		}
		return nullptr;
	}


	ExportCacheEntry* Add(uint64_t FileOffset, uint32_t FileIndex, uint32_t Size)
	{
		// If adding one will cross out fullness threshold, rebalance
		if (10*(Count + 1) > 7*CountFromMask(AllocMask)) // >70%
		{
			// Alloc size must be all 1s so we can use it as a mask.
			uint32_t NewAllocMask;
			if (CountFromMask(AllocMask) < 31)
			{
				NewAllocMask = 31;
			}
			else
			{
				NewAllocMask = (AllocMask << 1) | 1;
			}

			ExportCacheEntry* NewTable = (ExportCacheEntry*)malloc(sizeof(ExportCacheEntry) * CountFromMask(NewAllocMask));
			memset(NewTable, 0, sizeof(ExportCacheEntry) * CountFromMask(NewAllocMask));
			if (Count)
			{
				for (uint32_t i = 0; i < CountFromMask(AllocMask); i++)
				{
					if (Table[i].Taken)
					{
						ExportCacheEntry* RehashedEntry = InternalAdd(NewTable, NewAllocMask, Table[i].FileOffset, Table[i].FromFile, Table[i].Size);
						memcpy(RehashedEntry, Table + i, sizeof(ExportCacheEntry));
					}
				}

				free(Table);
			}

			Table = NewTable;
			AllocMask = NewAllocMask;
		}

		Count++;
		return InternalAdd(Table, AllocMask, FileOffset, FileIndex, Size);
	}

	ExportCacheEntry* Find(uint64_t FileOffset, uint32_t FileIndex, uint32_t Size)
	{
		if (Count == 0)
			return nullptr;

		uint64_t Hash = HashKey(FileOffset, FileIndex, Size);
		uint32_t Bucket = Hash & AllocMask;
		for (;;)
		{
			if (Table[Bucket].Taken &&
				Table[Bucket].FileOffset == FileOffset &&
				Table[Bucket].FromFile == FileIndex &&
				Table[Bucket].Size == Size)
			{
				return Table + Bucket;
			}

			if (!Table[Bucket].Taken)
			{
				return nullptr;
			}

			Bucket = (Bucket + 1) & AllocMask;
		}
	}

	void Remove(uint64_t FileOffset, uint32_t FileIndex, uint32_t Size)
	{
		uint64_t Hash = HashKey(FileOffset, FileIndex, Size);
		uint32_t Bucket = Hash & AllocMask;
		for (;;)
		{
			if (Table[Bucket].Taken &&
				Table[Bucket].FileOffset == FileOffset &&
				Table[Bucket].FromFile == FileIndex &&
				Table[Bucket].Size == Size)
			{
				// We need to remove this spot, but we don't know how many entries past
				// us would get orphaned, so we need to migrate entries down for as long
				// as it takes until we would prevent them from being in the right spot.
				// When that happens, we instead leave an empty spot.
				memset(Table + Bucket, 0, sizeof(ExportCacheEntry));
				break;
			}

			if (!Table[Bucket].Taken)
			{
				printf("removed nonexistent\n");
				// Key didn't exist.
				return;
			}

			Bucket = (Bucket + 1) & AllocMask;
		}

		// Now migrate down. We have to keep going until we encounter an empty spot.
		uint32_t SpaceBucket = Bucket;
		for (;;)
		{
			Bucket = (Bucket + 1) & AllocMask;

			if (!Table[Bucket].Taken)
			{
				break;
			}
			
			uint64_t BucketHash = HashKey(Table[Bucket].FileOffset, Table[Bucket].FromFile, Table[Bucket].Size);
			uint32_t DesiredBucket = BucketHash & AllocMask;

			// This entry wants to be at DesiredBucket, but is at Bucket.
			bool CanSwap;
			if (DesiredBucket == Bucket)
			{
				CanSwap = false;
			}
			else if (DesiredBucket < Bucket) // haven't wrapped
			{
				CanSwap = (DesiredBucket <= SpaceBucket && SpaceBucket < Bucket);
			}
			else // wrapped.
			{
				CanSwap = (SpaceBucket >= DesiredBucket || SpaceBucket < Bucket);
			}

			if (CanSwap)
			{
				memcpy(Table + SpaceBucket, Table + Bucket, sizeof(ExportCacheEntry));
				memset(Table + Bucket, 0, sizeof(ExportCacheEntry));
				SpaceBucket = Bucket;
			}
		}

		Count--;

		// If our density drops too far, reallocate. 
		if (CountFromMask(AllocMask) > 31) // can't shrink more than this.
		{
			uint32_t NewAllocMask = AllocMask >> 1;
			// Can we maintain <70% fullness?
			if (10*(Count) < 7*CountFromMask(NewAllocMask))
			{
				// Shrink.
				ExportCacheEntry* NewTable = (ExportCacheEntry*)malloc(sizeof(ExportCacheEntry) * CountFromMask(NewAllocMask));
				memset(NewTable, 0, sizeof(ExportCacheEntry) * CountFromMask(NewAllocMask));
				for (uint32_t i = 0; i < CountFromMask(AllocMask); i++)
				{
					if (Table[i].Taken)
					{
						ExportCacheEntry* RehashedEntry = InternalAdd(NewTable, NewAllocMask, Table[i].FileOffset, Table[i].FromFile, Table[i].Size);
						memcpy(RehashedEntry, Table + i, sizeof(ExportCacheEntry));
					}
				}

				free(Table);
				Table = NewTable;
				AllocMask = NewAllocMask;
			}
		}
	}

};

namespace EPayloadChunkState
{
	enum Value
	{
		Available,
		Reading,
		Ready,
		Invalid,
		Released
	};
}

struct PayloadChunkState
{
	uint16_t PayloadFileIndex;
	uint8_t BufferIndex;
	bool PendingDelete;

	// Read finalization get set by the read thread, but is usually read from main thread.
	Atomic8 ChunkState;
};

enum class ESectionState : uint8_t
{
	// These need to be in processing order as we use > to determine if something has
	// past a desired state.

	Starting,

	ReadingState,
	StateHash,
	Exports,
	Imports,
	WriteHash,
	Write,
	WaitingForWrite,
	Cleanup,
	WaitingForTruncates,
	Complete,
	Failed,
};

struct FileSectionContext
{
	uint32_t FileIndex=0;

	// Index into Context.Sections
	uint32_t SectionIndex=0;

	// Index into Context.Exports
	uint32_t ExportsIndex=0;

	// We need to save off where we started imports so we can iterate again.
	const uint8_t* StartTypePtr = nullptr;
	const uint8_t* StartImportPtr = nullptr;

	PippenBitReader ImportTypeReader;
	PippenImportStreamReader ImportStream;

	uint32_t ExportCount = 0;
	uint32_t ImportCount = 0;

	// Where this section is in the output file.
	uint64_t SectionOffsetInFile=0;

	int32_t WriteSectionSize=0;
	int32_t ReadSectionSize=0;

	uint32_t PayloadChunkIndex = 0;

	// If set, this is the first payload chunk we read.
	uint32_t StartedPayloadChunkIndex = ~0U;

	// If set, this is the lowest chunk index we _complete_. It's very possible we touch a payload chunk but don't complete it.
	uint32_t CompletedPayloadChunkIndex = ~0U;

	// Where we are currently reading data from.
	uint32_t PayloadChunkDataOffset=0;

	ESectionState State = ESectionState::Starting;

	// State for the current step copied from the data stream if we need to go latent on the section.
	ImportStreamState SavedLoopState;
	uint32_t CurrentStateCurrentIndex = ~0U;
	uint32_t CurrentStateSectionOffset = 0;
	bool HasCheckedExportsReadiness = false;
	bool HasCheckedPatchChunkReadiness = false;

	// This is the data that was read off disk to determine what we need to do
	uint8_t* StateBuffer = nullptr;
	uint64_t StateXxHash = 0;
	uint32_t StateBufferFillLevel = 0;

	// We assemble the new data into this buffer.
	uint8_t* WriteBuffer = nullptr;
	uint32_t WriteBufferFillLevel = 0;

	bool ForceBackupRead=false;
	uint32_t KickedBackupReads = 0;
	Atomic32 CompletedBackupReads;
	bool BackupReadFailed = false;

	// Whole-section backup reads issued for this section so far.
	uint32_t SectionBackupReadAttempts = 0;

	uint32_t IoOutstandingCount = 0;
	Atomic32 IoCompleteCount = {};
	Atomic32 IoSuccessCount = {}; // has to be atomic if we every use multiple outstanding reads as we can have >1 read thread.
	bool IoFailureWasDiskSpace;

	void Init()
	{
		CurrentStateCurrentIndex = ~0U;
		StartedPayloadChunkIndex = ~0U;
		CompletedPayloadChunkIndex = ~0U;
	}
};

// This is a read request that we passed back to the calling code to fulfill when
// we run into an issue.
struct BackupRead
{
	uint64_t Id;
	FileSectionContext* FileSection;

	// Reads can either be for the entire section or for a single import that failed. What 
	// the actual purpose is depends on the state of the requesting section - all we do
	// is tell the section when the read is done.
};

constexpr uint32_t WorkingPayloadChunkCount = 4;

enum class EPayloadFileState : uint8_t
{
	Unopened,
	Open,
	Invalid
};

struct PayloadFileContext
{
	PippenFileHandle File;
	uint64_t InitialFileSize;
	uint32_t StartChunkIndex;
	uint32_t EndChunkIndex;
	EPayloadFileState State = EPayloadFileState::Unopened;
	AddressMutex StateLock;
};


#define READ_TYPE_NONE 0
#define READ_TYPE_INSTALLED 1
#define READ_TYPE_PAYLOAD 2
#define READ_TYPE_STATE 3
#define READ_TYPE_TRUNCATE 4
#define READ_TYPE_DELETE 5

struct FileReadJob
{
	uint8_t Type = READ_TYPE_NONE;
	uint32_t PayloadFileIndex = 0;
	uint64_t Offset = 0;
	uint8_t* Destination = 0;
	uint64_t Count = 0;
	PippenFileHandle FileHandle = nullptr;

	struct PippenApplyContext* Context = nullptr;
	FileSectionContext* SectionContext = nullptr;

	PayloadChunkState* WorkingChunk = nullptr;
	uint8_t* Data = nullptr;
};

#define WRITE_TYPE_NONE 0
#define WRITE_TYPE_DATA 1
struct FileWriteJob
{
	uint8_t Type = WRITE_TYPE_NONE;
	uint32_t PayloadFileIndex = 0;
	uint64_t Offset = 0;
	uint8_t* Source = 0;
	uint64_t Count = 0;
	PippenFileHandle FileHandle = nullptr;

	struct PippenApplyContext* Context = nullptr;
	FileSectionContext* SectionContext = nullptr;
};

struct PayloadChunkJob
{
	PayloadChunkState* WorkingChunk = nullptr;
	struct PippenApplyContext* Context;
	uint8_t* Data = nullptr;
};

#define FOREVER 0xffffffff
struct AddressSemaphore
{
	uint32_t ReleasedCount = 0;
	bool Acquire(uint32_t Milliseconds)
	{
		for (;;)
		{
			// Anything available?
			uint32_t CountAvailable = AtomicLoadAcquire32(&ReleasedCount);
			if (CountAvailable)
			{
				if (AtomicCAS32(&ReleasedCount, CountAvailable, CountAvailable-1))
				{
					// Got it
					return true;
				}

				// Need to read again and see if there's another available.
				continue;
			}

			// Undesirable value is 0 from above - wake us if it's anything else.
			if (!HAL.WaitOnAddressFn(&ReleasedCount, 0, Milliseconds))
			{
				return false;
			}
		}
	}
	void Release()
	{
		AtomicAdd32(&ReleasedCount, 1);
		HAL.WakeByAddressFn(&ReleasedCount, false);
	}
	void ReleaseCount(uint32_t Count)
	{
		AtomicAdd32(&ReleasedCount, Count);
		HAL.WakeByAddressFn(&ReleasedCount, true);
	}
};

struct PippenThreadPack
{
	PippenThreadPackParameters Options;

	Atomic32 ReferenceCount;
	void** Threads;

	Atomic8 CloseThreads;

	AddressMutex ContextsMutex;
	PippenApplyContext* Contexts = nullptr;

	AddressSemaphore ReadJobSemaphore;
	AddressSemaphore WriteJobSemaphore;
	AddressSemaphore ProcessJobSemaphore;

	void AddRef()
	{
		ReferenceCount.Add(1);
	}
	
};

struct OpenPatchFile
{
	uint32_t FileIndex;
	PippenFileHandle Handle;
	uint64_t CachedFileSize;
};

static OpenPatchFile* PatchFileLowerBound(PODVector<OpenPatchFile>* OpenFiles, uint32_t LookingForIndex)
{
	OpenPatchFile* Base = OpenFiles->Data;
	uint32_t Limit = OpenFiles->Count;

	while (Limit > 0) 
	{
		uint32_t Midpoint = Limit / 2; 
		OpenPatchFile* Check = Base + Midpoint; 
		if (Check->FileIndex < LookingForIndex) 
		{
			Base = Check + 1;
			Limit -= Midpoint + 1;
		}
		else
		{
			Limit = Midpoint;
		}
	}
	return Base;
}


struct PippenApplyContext
{
	PippenApplyCreateParameters Options;
	bool Encrypted; // if true, EncryptionKey must be set and will be used to decrypt the metadata and the payload files.

	// Set if the patch was generated as a repair only patch or if passed as an option. In this case
	// any time the state hash doesn't match the "new" data value it's an automatic backup read as it's
	// assumed there's no access to any imports.
	bool RepairOnly;

	char* InstallDirectory;
	char* PayloadBaseFileName;

	PippenMetadataHeader PatchHeader; // Copied from file.
	uint8_t* PatchMetaBuffer;

	// Pointers in to the loaded patch metadata (PatchMetaBuffer)
	const PippenMetadata* PatchMeta;
	const PippenFileInfo* PatchFiles;
	const uint32_t* PayloadFileChunkCounts;
	const char* StringTableBase;
	const FPippenSectionMetadata* Sections;
	const uint8_t* ImportCounts;
	const uint8_t* ExportCounts;
	const FPippenSectionMetadata::FExport* Exports;
	const PippenPatchDataChunkMetadata* PayloadChunkMeta;
	const uint8_t* ImportByteStream;
	const uint8_t* ImportTypeStream;

	// In memory data store.
	ExportCacheHashTable ExportsCache;
	uint64_t ExportsCacheBytes = 0;
	uint64_t PeakExportsCacheBytes = 0;

	PODVector<OpenPatchFile> OpenFiles;
	uint32_t PeakOpenFiles = 0;

	PODVector<uint8_t*> AllocatedSectionBuffers;
	PODVector<uint8_t*> AvailableSectionBuffers;

	// The decompressed payload chunks we have in flight.
	PayloadChunkState* PayloadChunkStates = nullptr; // [Context.PatchMeta->PatchDataChunkCount]
	int32_t WorkingPayloadChunkOutstanding = 0;
	uint8_t* PayloadChunkBuffers[WorkingPayloadChunkCount];
	uint32_t PayloadChunkBufferOwners[WorkingPayloadChunkCount];

	// We start this invalid because we don't want to start preloading until we know we're going to need
	// payload chunks - this is because when we're resuming we want to start preloading the chunks we actually
	// care about, not a bunch of stuff we're skipping that likely has been truncated off anyway.
	uint32_t NextPayloadChunkPreloadIndex = ~0U;

	// Application progress
	uint32_t CurrentFileIndex = 0;
	uint32_t FileBaseSectionIndex = 0;
	uint32_t FileCompletedSectionCount = 0;

	AddressMutex BackupReadLock;
	PODVector<BackupRead> BackupReads;
	uint64_t NextBackupReadId = 1;

	PayloadFileContext* PayloadFiles = nullptr; // [PatchMeta->PayloadFileCount]
	FileSectionContext* FileSectionsContexts = nullptr; // [TotalSections]

	Atomic64 TotalDecompressCycles;
	Atomic64 TotalDecompressBytes;
	Atomic64 TotalStateReadBytes;
	Atomic64 TotalReadAheadBytes;
	Atomic64 TotalPayloadReadBytes;
	Atomic32 ActiveReadCount;
	Atomic64 StartReadCycles;
	Atomic64 TotalReadCycles;
	Atomic64 TotalWriteCycles;
	Atomic64 TotalWriteBytes;
	uint64_t TotalExportsCycles;

	Atomic64 DecryptCycles;
	Atomic64 DecryptedBytes;

	uint32_t ReadSectionCount;
	uint32_t WriteSectionCount;

	AddressSemaphore ReadDoneSemaphore;
	
	uint32_t PatchTotalSections = 0;
	uint64_t PatchTotalSectionBytes = 0;
	uint64_t PatchCompletedSectionBytes = 0;
	Atomic64 PatchProgress;

	PippenApplyRunResult Error = PippenApplyRunResult_Success;

	Atomic8 Paused;
	Atomic8 Abort;
	bool WriteThreadDiskSpaceLatch = false;

	// Used for abort job draining.
	Atomic32 OutstandingJobCount;

	PippenApplyContext* NextContextInThreadPack = nullptr;
	bool DidAddToThreadPack = false;
	bool ThreadPackReferenceTaken = false;

	AddressMutex ReadJobLock;
	PODVector<FileReadJob> ReadJobs;
	AddressMutex WriteJobLock;
	PODVector<FileWriteJob> WriteJobs;
	AddressMutex ProcessJobLock;
	PODVector<PayloadChunkJob> PayloadChunkJobs;

	void Init()
	{
		NextBackupReadId = 1;
		NextPayloadChunkPreloadIndex = ~0U;
	}
	
	void Destroy();
};

#define REPORT_CONTEXT(Format, ...) Report(Context->Options.LogContextPtr, Format, ## __VA_ARGS__)
#define REPORT_CONTEXT_REF(Format, ...) Report(Context.Options.LogContextPtr, Format, ## __VA_ARGS__)

static void RemovePatchFile_MainThread(PippenApplyContext* Context, uint32_t FileIndex)
{
	OpenPatchFile* PatchFile = PatchFileLowerBound(&Context->OpenFiles, FileIndex);
	if (PatchFile != Context->OpenFiles.End() &&
		PatchFile->FileIndex == FileIndex)
	{
		Context->OpenFiles.RemoveAtItem(PatchFile);
	}
	else
	{
		REPORT_CONTEXT("Couldn't find file to close!!");
		PIPPEN_TRAP();
	}
}

// MustExist: open read-only and never create the file. If a file is being deleted and was already
// deleted in a previous run we don't want to error, and we also don't want to create the file again
// only to delete it again moments later.
static OpenPatchFile* GetPatchFile_MainThread(PippenApplyContext* Context, uint32_t FileIndex, bool MustExist = false, bool* OutFileMissing = nullptr)
{
	if (OutFileMissing)
	{
		*OutFileMissing = false;
	}

	OpenPatchFile* PatchFile = PatchFileLowerBound(&Context->OpenFiles, FileIndex);
	if (PatchFile != Context->OpenFiles.End() &&
		PatchFile->FileIndex == FileIndex)
	{
		return PatchFile;
	}

	tmZone(0, 0, "Opening Patch File");

	// The file isn't already open so we need to open it.
	char* PatchFileName = AllocatePatchFileName(Context->InstallDirectory, Context->StringTableBase + Context->PatchFiles[FileIndex].FileNameStringTableIndex);

	bool FileMissing = false;
	PippenFileHandle OldFile = HAL.FileOpenFn(Context->Options.FileContextPtr, PatchFileName,
		MustExist ? PippenFileOpenExisting : PippenFileOpenAlways, true, !MustExist, &FileMissing);
	if (OutFileMissing)
	{
		*OutFileMissing = FileMissing;
	}
	if (!OldFile)
	{
		if (!MustExist)
		{
			// Can't open our install for edit!
			REPORT_CONTEXT("Failed to open install file %s", PatchFileName);
		}
		free(PatchFileName);
		return nullptr;
	}
	free(PatchFileName);

	PatchFile = Context->OpenFiles.InsertZeroed(PatchFile - Context->OpenFiles.Data);
	PatchFile->CachedFileSize = HAL.FileSizeFn(Context->Options.FileContextPtr, OldFile);
	PatchFile->Handle = OldFile;
	PatchFile->FileIndex = FileIndex;

	if (Context->OpenFiles.Count > Context->PeakOpenFiles)
	{
		Context->PeakOpenFiles = Context->OpenFiles.Count;
	}

	return PatchFile;
}



static void ReleaseSectionBuffer(PippenApplyContext* Context, uint8_t* Buffer)
{
	if (Buffer)
	{
		// \todo debug checks
		uint32_t i = 0;
		for (; i < Context->AllocatedSectionBuffers.Count; i++)
		{
			if (Context->AllocatedSectionBuffers.Data[i] == Buffer)
			{
				break;
			}
		}
		if (i == Context->AllocatedSectionBuffers.Count)
		{
			REPORT_CONTEXT("Released unknown section buffer");
		}
		i = 0;
		if (Context->AvailableSectionBuffers.Count)
		{
			for (; i < Context->AvailableSectionBuffers.Count; i++)
			{
				if (Context->AvailableSectionBuffers.Data[i] == Buffer)
				{
					break;
				}
			}
			if (i != Context->AvailableSectionBuffers.Count)
			{
				REPORT_CONTEXT("double released section buffer");
			}
		}

		Context->AvailableSectionBuffers.PushBackDirect(Buffer);
	}
}

static uint8_t* GetSectionBuffer(PippenApplyContext* Context)
{
	if (Context->AvailableSectionBuffers.Count == 0)
	{
		uint8_t* Buffer = (uint8_t*)malloc(Context->PatchMeta->SectionSize);
		Context->AllocatedSectionBuffers.PushBackDirect(Buffer);
		return Buffer;
	}
	else
	{
		Context->AvailableSectionBuffers.Count--;
		return Context->AvailableSectionBuffers.Data[Context->AvailableSectionBuffers.Count];
	}
}


static uint64_t GetOffsetToPayloadChunk(PippenApplyContext* Context, uint16_t PayloadFileIndex, uint32_t ChunkIndex)
{
	// We read backwards in the file. We can't use the file size to determine where to read from
	// as we might be resuming and have an already truncated file. So instead we count up from where
	// we started in this patch file.
	int64_t OffsetToChunk = 0;
	for (uint32_t PayloadChunkIndex = Context->PayloadFiles[PayloadFileIndex].StartChunkIndex; PayloadChunkIndex < ChunkIndex; PayloadChunkIndex++)
	{
		OffsetToChunk += Context->PayloadChunkMeta[PayloadChunkIndex].CompressedSize;
	}
	return OffsetToChunk;
}

// Called within the working chunk lock.
static bool KickPayloadChunkRead_MainThread(PippenApplyContext* Context, uint32_t ChunkIndex)
{
	PayloadChunkState* WorkingChunk = Context->PayloadChunkStates + ChunkIndex;

	{
		if (Context->PayloadFiles[WorkingChunk->PayloadFileIndex].State == EPayloadFileState::Invalid)
		{
			// If the file is bad, we can't do anything.
			REPORT_CONTEXT("Marking chunk index %d as invalid due to bad payload file %d", ChunkIndex, WorkingChunk->PayloadFileIndex);
			WorkingChunk->ChunkState.Store(EPayloadChunkState::Invalid);
			return false;
		}
	}

	if (WorkingChunk->ChunkState.Load() != EPayloadChunkState::Invalid)
	{
		// Once we assign ChunkState reading, the read thread now is the only thing that can write to this
		// variable - the main thread is waiting for invalid or ready.
		WorkingChunk->ChunkState.Store(EPayloadChunkState::Reading);

		uint64_t Offset = GetOffsetToPayloadChunk(Context, WorkingChunk->PayloadFileIndex, ChunkIndex);
		Context->OutstandingJobCount.Add(1);
		Context->ReadJobLock.Lock();
		{
			FileReadJob* Job = Context->ReadJobs.PushBackZeroed();
			Job->Type = READ_TYPE_PAYLOAD;
			Job->Offset = Offset;
			Job->Count = Context->PayloadChunkMeta[ChunkIndex].CompressedSize;
			Job->FileHandle = Context->PayloadFiles[WorkingChunk->PayloadFileIndex].File;
			Job->WorkingChunk = WorkingChunk;
			Job->Context = Context;
		}
		Context->ReadJobLock.Unlock();
		((PippenThreadPack*)Context->Options.ThreadPack)->ReadJobSemaphore.Release();
		return true;
	}
	return false;
}

static bool GetPayloadFileForChunk(PippenApplyContext* Context, uint32_t ChunkIndexNeeded, uint16_t* OutPayloadFileIndex)
{
	uint16_t PayloadFileIndex = 0;
	for (; PayloadFileIndex < Context->PatchMeta->PayloadFileCount; PayloadFileIndex++)
	{
		if (Context->PayloadFiles[PayloadFileIndex].EndChunkIndex > ChunkIndexNeeded)
		{
			break;
		}
	}

	if (PayloadFileIndex == Context->PatchMeta->PayloadFileCount)
	{
		return false;
	}
	*OutPayloadFileIndex = PayloadFileIndex;
	return true;
}

static PayloadChunkState* GetPayloadChunk_MainThread(PippenApplyContext* Context, uint32_t ChunkIndexNeeded)
{
	// Already available or known to be bad?
	uint8_t State = Context->PayloadChunkStates[ChunkIndexNeeded].ChunkState.Load();
	if (State == EPayloadChunkState::Ready ||
		State == EPayloadChunkState::Invalid ||
		State == EPayloadChunkState::Released) // can get release from the preloader at the moment
	{
		return &Context->PayloadChunkStates[ChunkIndexNeeded];
	}

	if (State == EPayloadChunkState::Reading)
	{
		return nullptr;
	}

	// Do we have any available slots
	if (Context->WorkingPayloadChunkOutstanding == WorkingPayloadChunkCount)
	{
		return nullptr;
	}

	// Find the slot.
	uint32_t BufferSlot = 0;
	for (; BufferSlot < WorkingPayloadChunkCount; BufferSlot++)
	{
		if (Context->PayloadChunkBufferOwners[BufferSlot] == ~0U)
		{
			break;
		}
	}

	Context->PayloadChunkBufferOwners[BufferSlot] = ChunkIndexNeeded;
	Context->PayloadChunkStates[ChunkIndexNeeded].BufferIndex = BufferSlot;
	Context->WorkingPayloadChunkOutstanding++;

	REPORT_CONTEXT("    Decompressing patch chunk index %d/%d", ChunkIndexNeeded, Context->PatchMeta->PatchDataChunkCount);

	if (KickPayloadChunkRead_MainThread(Context, ChunkIndexNeeded))
	{
		return nullptr; // now waiting on read
	}

	// Otherwise, payload file is bad somehow, already marked as invalid.
	return &Context->PayloadChunkStates[ChunkIndexNeeded];
}


static bool DecryptBuffer(const uint8_t* Key /* [32] */, const uint32_t* IV /* [3] */, const uint32_t* AuthTag /* [4] */, const uint8_t* InCiphertext, uint8_t* OutCleartext, uint32_t BufferSize)
{
	bool Succeeded = true;
	EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();

	if (ctx == nullptr ||
		!EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, Key, (uint8_t*)IV))
	{
		Succeeded = false;
	}

	int32_t DeBytes = 0;
	if (Succeeded &&
		!EVP_DecryptUpdate(ctx, OutCleartext, &DeBytes, InCiphertext, (int32_t)BufferSize))
	{
		Succeeded = false;
	}

	// \todo can we check debytes here

	uint32_t LocalAuthTag[4];
	memcpy(LocalAuthTag, AuthTag, 16);
	if (Succeeded &&
		!EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, LocalAuthTag))
	{
		Succeeded = false;
	}

	int32_t FinalBytes = 0;
	if (Succeeded &&
		!EVP_DecryptFinal(ctx, OutCleartext + DeBytes, &FinalBytes))
	{
		Succeeded = false;
	}

	if (FinalBytes != 0)
	{
		Succeeded = false;
	}

	EVP_CIPHER_CTX_free(ctx);
	return Succeeded;
}

static bool HashCheckBuffer(const uint32_t* AuthTag /* [4] */, const uint8_t* InBuffer, uint32_t BufferSize)
{
	uint64_t DiskDataHash = PippenApplyXxHashBuffer(InBuffer, BufferSize);

	uint64_t CheckHash = (uint64_t)AuthTag[1] << 32;
	CheckHash |= AuthTag[0];
	return CheckHash == DiskDataHash;
}

static bool DecryptOrHashCheckBuffer(const uint8_t* Key /* [32] */, const uint32_t* IV /* [3] */, const uint32_t* AuthTag /* [4] */, const uint8_t* InCiphertext, uint8_t* OutCleartext, uint32_t BufferSize)
{
	if (Key)
	{
		return DecryptBuffer(Key, IV, AuthTag, InCiphertext, OutCleartext, BufferSize);
	}
	else
	{
		if (!HashCheckBuffer(AuthTag, InCiphertext, BufferSize))
		{
			return false;
		}
		memcpy(OutCleartext, InCiphertext, BufferSize);
		return true;
	};
}

static bool EncryptBuffer(const uint8_t* Key /* [32] */, uint32_t* OutIV /* [3] */, uint32_t* OutAuthTag /* [4] */, const uint8_t* InCleartext, uint8_t* OutCiphertext, uint32_t BufferSize)
{
	bool Succeeded = true;
	if (Key != nullptr)
	{
		EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
		Succeeded = ctx != nullptr;

		if (Succeeded &&
			!RAND_bytes((uint8_t*)OutIV, 12))
		{
			Succeeded = false;
		}

		if (Succeeded &&
			EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, Key, (uint8_t*)OutIV) != 1)
		{
			Succeeded = false;
		}

		int32_t EncryptedBytes = 0;
		if (Succeeded)
		{
			if (EVP_EncryptUpdate(ctx, OutCiphertext, &EncryptedBytes, InCleartext, BufferSize) != 1)
			{
				Succeeded = false;
			}
		}

		if (Succeeded)
		{
			int32_t FinalBytes = 0;
			if (EVP_EncryptFinal_ex(ctx, OutCiphertext + EncryptedBytes, &FinalBytes) != 1)
			{
				Succeeded = false;
			}
			if (FinalBytes != 0)
			{
				Succeeded = false;
			}
		}

		if (Succeeded &&
			EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, OutAuthTag) != 1)
		{
			Succeeded = false;
		}

		if (EncryptedBytes != BufferSize)
		{
			Succeeded = false;
		}

		EVP_CIPHER_CTX_free(ctx);
	}
	else
	{
		// Hash the chunk for integrity checking.
		uint64_t ChunkHash = PippenApplyXxHashBuffer(InCleartext, BufferSize);

		OutAuthTag[0] = (uint32_t)(ChunkHash & 0xffff'ffffu);
		OutAuthTag[1] = (uint32_t)((ChunkHash >> 32) & 0xffff'ffffu);

		memcpy(OutCiphertext, InCleartext, BufferSize);
	}

	return Succeeded;
}

static void PayloadChunkProcessThreadFn(void* ThreadParam)
{
	PippenThreadPack* ThreadPack = (PippenThreadPack*)ThreadParam;
	tmThreadName(0, 0, "Process Thread");
	tmTrackOrder(0, 0, 11);
	for (;;)
	{
		if (ThreadPack->CloseThreads.Load())
		{
			return;
		}

		PayloadChunkJob Job;

		// Find a context that's ready to do work.
		ThreadPack->ContextsMutex.Lock();
		PippenApplyContext* JobContext = ThreadPack->Contexts;

		while (JobContext)
		{
			if (!JobContext->Paused.Load())
			{
				JobContext->ProcessJobLock.Lock();

				if (JobContext->PayloadChunkJobs.Count)
				{
					Job = JobContext->PayloadChunkJobs.Data[0];
					JobContext->PayloadChunkJobs.RemoveAtIndex(0);
				}

				JobContext->ProcessJobLock.Unlock();

				if (Job.WorkingChunk)
				{
					break;
				}
			}
			JobContext = JobContext->NextContextInThreadPack;
		}

		ThreadPack->ContextsMutex.Unlock();

		if (Job.WorkingChunk == nullptr)
		{
			// no work.
			{
				ThreadPack->ProcessJobSemaphore.Acquire(FOREVER);
			}
			continue;
		}

		bool Succeeded = true;

		// The read thread passes an empty buffer if we couldn't get the payload data
		if (!Job.Data)
		{
			Report(JobContext->Options.LogContextPtr, "Failing chunk processing for due to bad disk read on file %d", Job.WorkingChunk->PayloadFileIndex);
			Succeeded = false;
		}
		else if (Job.Context->Abort.Load())
		{
			free(Job.Data);
			Job.Data = nullptr;
			Succeeded = false;
		}

		if (Succeeded)
		{
			const PippenPatchDataChunkMetadata* ChunkMetadata = Job.Context->PayloadChunkMeta + (Job.WorkingChunk - Job.Context->PayloadChunkStates);

			uint8_t* DecryptedData = nullptr;
			
			if (Job.Context->Encrypted)
			{
				tmZone(0, 0, "Decrypt");

				DecryptedData = (uint8_t*)malloc(ChunkMetadata->CompressedSize);

				uint64_t DeStart = HAL.FastWallClockFn();

				bool UseInternalDecrypt = true;
				if (Job.Context->Options.ExternalDecryptFn)
				{
					PippenDecryptResult DecryptResult = Job.Context->Options.ExternalDecryptFn(
						ChunkMetadata->GcmIV,
						ChunkMetadata->GcmAuthTag,
						Job.Data,
						DecryptedData,
						ChunkMetadata->CompressedSize,
						Job.Context->Options.ExternalDecryptContextPtr
					);
					if (DecryptResult == PippenDecryptResult_Success)
					{
						UseInternalDecrypt = false;
					}
					else if (DecryptResult == PippenDecryptResult_Failed)
					{
						Succeeded = false;
					}
					else
					{
						UseInternalDecrypt = true;
					}
				}

				if (UseInternalDecrypt)
				{
					Succeeded = DecryptBuffer(Job.Context->Options.EncryptionKey, 
						ChunkMetadata->GcmIV,
						ChunkMetadata->GcmAuthTag,
						Job.Data,
						DecryptedData,
						ChunkMetadata->CompressedSize);
				}

				if (!Succeeded)
				{
					Report(JobContext->Options.LogContextPtr, "Payload decrypt failure");
				}
				
				uint64_t DeEnd = HAL.FastWallClockFn();

				free(Job.Data);
				Job.Data = nullptr;

				Job.Context->DecryptCycles.Add(DeEnd-DeStart);
				Job.Context->DecryptedBytes.Add(ChunkMetadata->CompressedSize);
			}
			else
			{
				tmZone(0, 0, "Hash");
				if (!HashCheckBuffer(ChunkMetadata->GcmAuthTag,
					Job.Data,
					ChunkMetadata->CompressedSize))
				{
					Report(JobContext->Options.LogContextPtr, "Payload chunk hash failure");
					free(Job.Data);
					Job.Data = nullptr;
					Succeeded = false;
				}
				else
				{
					DecryptedData = Job.Data;
					Job.Data = nullptr;
				}
			}

			if (Succeeded)
			{
				tmZone(0, 0, "Decompress");
				uint32_t DataLen = ChunkMetadata->UncompressedSize;

				Job.Context->PayloadChunkBuffers[Job.WorkingChunk->BufferIndex] = (uint8_t*)malloc(DataLen);

				uint64_t DecStart = HAL.FastWallClockFn();

				OO_SINTa DecompressedSize = OodleLZ_Decompress(
					DecryptedData, ChunkMetadata->CompressedSize,
					Job.Context->PayloadChunkBuffers[Job.WorkingChunk->BufferIndex], DataLen);
				if (DecompressedSize == 0 ||
					DecompressedSize != DataLen)
				{
					Succeeded = false;
				}

				uint64_t DecEnd = HAL.FastWallClockFn();
				Job.Context->TotalDecompressCycles.Add(DecEnd - DecStart);
				Job.Context->TotalDecompressBytes.Add(ChunkMetadata->CompressedSize);
			}

			free(DecryptedData);
		}

		{
			Job.WorkingChunk->ChunkState.Store(Succeeded ? EPayloadChunkState::Ready : EPayloadChunkState::Invalid);
		}

		// This is the completion of the READ_TYPE_PAYLOAD job.
		Job.Context->OutstandingJobCount.Add(-1);

		Job.Context->ReadDoneSemaphore.Release();
	}
}

static void ReadThreadFn(void* ThreadParam)
{
	PippenThreadPack* ThreadPack = (PippenThreadPack*)ThreadParam;
	tmThreadName(0, 0, "Read Thread");
	tmTrackOrder(0, 0, 10);
	tmZone(0, 0, "Read Thread");

	for (;;)
	{
		if (ThreadPack->CloseThreads.Load())
		{
			return;
		}

		FileReadJob Job;

		// Find a context that's ready to do work.
		ThreadPack->ContextsMutex.Lock();
		PippenApplyContext* JobContext = ThreadPack->Contexts;
		while (JobContext)
		{
			if (!JobContext->Paused.Load())
			{
				JobContext->ReadJobLock.Lock();

				if (JobContext->ReadJobs.Count)
				{
					Job = JobContext->ReadJobs.Data[0];
					JobContext->ReadJobs.RemoveAtIndex(0);
				}

				JobContext->ReadJobLock.Unlock();
				if (Job.Type != READ_TYPE_NONE)
				{
					break;
				}
			}
			JobContext = JobContext->NextContextInThreadPack;
		}

		ThreadPack->ContextsMutex.Unlock();

		if (Job.Type == READ_TYPE_NONE)
		{
			// no work, wait.
			{
				ThreadPack->ReadJobSemaphore.Acquire(FOREVER);
			}
			continue;
		}

		if (Job.Type == READ_TYPE_TRUNCATE)
		{
			tmZone(0, 0, "Truncate");
			if (JobContext->Abort.Load() || !HAL.FileTruncateFn(JobContext->Options.FileContextPtr, Job.FileHandle, Job.Offset))
			{
				// Failure
			}
			else
			{
				Job.SectionContext->IoSuccessCount.Add(1);
			}

			Job.SectionContext->IoFailureWasDiskSpace = false;
			Job.SectionContext->IoCompleteCount.Add(1);
		}
		else if (Job.Type == READ_TYPE_DELETE)
		{
			tmZone(0, 0, "Delete");
			if (Job.Context->PayloadFiles[Job.PayloadFileIndex].File)
			{
				HAL.FileCloseFn(JobContext->Options.FileContextPtr, Job.Context->PayloadFiles[Job.PayloadFileIndex].File);
			}
			Job.Context->PayloadFiles[Job.PayloadFileIndex].File = 0;

			char* PayloadFileName = AllocatePayloadFileName(JobContext->PayloadBaseFileName, Job.PayloadFileIndex);

			if (JobContext->Abort.Load())
			{
				// nop.
			}
			else if (!HAL.FileDeleteFn(JobContext->Options.FileContextPtr, PayloadFileName))
			{
				Report(JobContext->Options.LogContextPtr, "Failed to delete payload file %s", PayloadFileName);
			}
			else
			{
				Job.SectionContext->IoSuccessCount.Add(1);
			}

			free(PayloadFileName);

			Job.SectionContext->IoFailureWasDiskSpace = false;
			Job.SectionContext->IoCompleteCount.Add(1);

		}
		else if (Job.Type == READ_TYPE_PAYLOAD)
		{
			tmEnter(0, TMZF_STALL, "Payload Lock");
			Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].StateLock.Lock();
			tmLeave(0);

			if (!Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].File)
			{
				tmZone(0, 0, "Payload Open");
				if (Job.Context->RepairOnly)
				{
					// We don't ever open payload files when repairing.
					Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].State = EPayloadFileState::Invalid;
				}
				else
				{
					char* PayloadFileName = AllocatePayloadFileName(JobContext->PayloadBaseFileName, Job.WorkingChunk->PayloadFileIndex);
					Report(JobContext->Options.LogContextPtr, "Opening %s for read at %'llu count %'llu", PayloadFileName, Job.Offset, Job.Count);

					Job.FileHandle = HAL.FileOpenFn(JobContext->Options.FileContextPtr, PayloadFileName, PippenFileOpenExisting, true, Job.Context->Options.Truncate, nullptr);

					if (!Job.FileHandle)
					{
						Report(JobContext->Options.LogContextPtr, "Failed to open %s", PayloadFileName);
						// We need to update the payload files with the failure as things could be waiting to queue
						// until it's no longer in Opening state, however we let the chunk failure fall through it's
						// normal failure path.
						Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].State = EPayloadFileState::Invalid;
					}
					else
					{
						Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].State = EPayloadFileState::Open;
						Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].File = Job.FileHandle;
					}

					free(PayloadFileName);
				}
			}

			Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].StateLock.Unlock();

			bool Succeeded = false;
			if (Job.Context->Abort.Load())
			{
				// nop
			}
			else if (Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].File)
			{
				tmZone(0, 0, "Payload Read");
				Job.Data = (uint8_t*)malloc(Job.Count);

				if (JobContext->ActiveReadCount.Add(1) == 0)
				{
					// since we hold an active slot, we know there's no other thread trying to read this. It happens
					// at least after we finish reading.
					JobContext->StartReadCycles.Store(HAL.FastWallClockFn());
				}
				

				Succeeded = HAL.FileReadAtFn(JobContext->Options.FileContextPtr, Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].File, Job.Data, Job.Count, Job.Offset);

				// Capture the start cycles before we release the active slot. If we don't, then another thread could have started
				// a ready and copied a new value before we read it.
				uint64_t StartCycles = JobContext->StartReadCycles.Load();
				if (JobContext->ActiveReadCount.Add(-1) == 1)
				{
					// We are the last active reader, add the cycles.
					JobContext->TotalReadCycles.Add(HAL.FastWallClockFn() - StartCycles);
				}

				if (!Succeeded)
				{
					// empty array signals failure to the processing thread so it carried the failure through
					free(Job.Data);
					Job.Data = nullptr;
					Report(JobContext->Options.LogContextPtr, "Failed to read payload file: %'llu bytes at %'llu, size is %'llu", Job.Count, Job.Offset, HAL.FileSizeFn(JobContext->Options.FileContextPtr, Job.Context->PayloadFiles[Job.WorkingChunk->PayloadFileIndex].File));
				}
				int64_t End = HAL.FastWallClockFn();
				Job.Context->TotalPayloadReadBytes.Add(Job.Count);
			}
			else
			{
				Report(JobContext->Options.LogContextPtr, "Empty file handle");
			}

			// Succeeded or not, punt the job to a processing thread so we can get back to reading.

			JobContext->ProcessJobLock.Lock();
			PayloadChunkJob* PatchJob = JobContext->PayloadChunkJobs.PushBackZeroed();
			PatchJob->WorkingChunk = Job.WorkingChunk;
			PatchJob->Context = Job.Context;
			PatchJob->Data = Job.Data;
			JobContext->ProcessJobLock.Unlock();
			ThreadPack->ProcessJobSemaphore.Release();
		}
		else // STATE or INSTALLED
		{
			//ReportFmt(*Job.Context, "read, count {} offset {:x} ", Job.Count, Job.Offset);
			bool Succeeded = false;
			if (JobContext->Abort.Load())
			{
				// nop
			}
			else
			{
				tmZone(0, 0, "Read %s", Job.Type == READ_TYPE_STATE ? "state" : "installed");

				if (JobContext->ActiveReadCount.Add(1) == 0)
				{
					// since we hold an active slot, we know there's no other thread trying to read this. It happens
					// at least after we finish reading.
					JobContext->StartReadCycles.Store(HAL.FastWallClockFn());
				}
				
				Succeeded = HAL.FileReadAtFn(JobContext->Options.FileContextPtr, Job.FileHandle, Job.Destination, Job.Count, Job.Offset);
				
				// Capture the start cycles before we release the active slot. If we don't, then another thread could have started
				// a ready and copied a new value before we read it.
				uint64_t StartCycles = JobContext->StartReadCycles.Load();
				if (JobContext->ActiveReadCount.Add(-1) == 1)
				{
					// We are the last active reader, add the cycles.
					JobContext->TotalReadCycles.Add(HAL.FastWallClockFn() - StartCycles);
				}

				if (Job.Type == READ_TYPE_STATE)
				{
					Job.Context->TotalStateReadBytes.Add(Job.Count);
				}
				else
				{
					Job.Context->TotalReadAheadBytes.Add(Job.Count);
				}
			}

			// We want to hash the state on the same core that the data showed up on, as in the hot path
			// we aren't touching the data further and we don't want to move caches if we don't need to.
			if (Job.Type == READ_TYPE_STATE && Succeeded)
			{
				tmZone(0, 0, "Hash");
				// We only hash if there's data so that we can distinguish between new data and zeroes.
				Job.SectionContext->StateXxHash = PippenApplyXxHashBuffer(Job.SectionContext->StateBuffer, Job.SectionContext->StateBufferFillLevel);
				//ReportFmt(*Job.Context, "StateHash: {} {:016x}", Job.SectionContext->StateBuffer.size(), Job.SectionContext->StateXxHash);
			}

			if (!Succeeded)
			{
				Report(JobContext->Options.LogContextPtr, "Failed read, count %'llu offset %'llu size is %'llu", Job.Count, Job.Offset, HAL.FileSizeFn(JobContext->Options.FileContextPtr, Job.FileHandle));
			}

			Job.SectionContext->IoFailureWasDiskSpace = false;
			if (Succeeded)
			{
				Job.SectionContext->IoSuccessCount.Add(1);
			}
			Job.SectionContext->IoCompleteCount.Add(1);
		}

		// Payload jobs still have another step on another thread, so we don't decrement yet.
		if (Job.Type != READ_TYPE_PAYLOAD)
		{
			Job.Context->OutstandingJobCount.Add(-1);
		}

		// signal read done to pump jobs.
		Job.Context->ReadDoneSemaphore.Release();
	}
}

static void WriteThreadFn(void* ThreadParam)
{
	PippenThreadPack* ThreadPack = (PippenThreadPack*)ThreadParam;
	tmThreadName(0, 0, "Write Thread");
	tmTrackOrder(0, 0, 9);
	for (;;)
	{
		if (ThreadPack->CloseThreads.Load())
		{
			return;
		}

		FileWriteJob Job;

		ThreadPack->ContextsMutex.Lock();
		PippenApplyContext* JobContext = ThreadPack->Contexts;
		while (JobContext)
		{
			if (!JobContext->Paused.Load())
			{
				JobContext->WriteJobLock.Lock();

				if (JobContext->WriteJobs.Count)
				{
					Job = JobContext->WriteJobs.Data[0];
					JobContext->WriteJobs.RemoveAtIndex(0);
				}

				JobContext->WriteJobLock.Unlock();
				if (Job.Type != WRITE_TYPE_NONE)
				{
					break;
				}
			}
			JobContext = JobContext->NextContextInThreadPack;
		}

		ThreadPack->ContextsMutex.Unlock();

		if (Job.Type == WRITE_TYPE_NONE)
		{
			// nothing in the jobs list, wait for work.
			{
				ThreadPack->WriteJobSemaphore.Acquire(FOREVER);
			}
			continue;
		}

		bool AbortSkipped = Job.Context->Abort.Load();

		PippenFileWriteResult Result = PippenFileWriteSuccess;
		uint64_t Start = HAL.FastWallClockFn();
		if (!AbortSkipped && Job.Type == WRITE_TYPE_DATA)
		{
			tmZone(0, 0, "Data");

			if (Job.Context->WriteThreadDiskSpaceLatch)
			{
				Result = PippenFileWriteOutOfDiskSpace;
			}
			else
			{
				//ReportFmt(*Job.Context, "Writing {:x} for section {} at offset {:x}", Job.Count, Job.SectionContext->SectionIndex, Job.Offset);
				Result = HAL.FileWriteAtFn(JobContext->Options.FileContextPtr, Job.FileHandle, Job.Source, Job.Count, Job.Offset);
				if (Result == PippenFileWriteOutOfDiskSpace)
				{
					// Latch this failure so the rest of the writes also immediately fail.
					Job.Context->WriteThreadDiskSpaceLatch = true;
				}
			}
		}
		uint64_t End = HAL.FastWallClockFn();
		if (!AbortSkipped)
		{
			Job.Context->TotalWriteCycles.Add(End-Start);
			Job.Context->TotalWriteBytes.Add(Job.Count);
		}

		if (Job.SectionContext)
		{
			Job.SectionContext->IoFailureWasDiskSpace = !AbortSkipped && Result == PippenFileWriteOutOfDiskSpace;
			if (!AbortSkipped && Result == PippenFileWriteSuccess)
			{
				Job.SectionContext->IoSuccessCount.Add(1);
			}
			Job.SectionContext->IoCompleteCount.Add(1);
		}

		Job.Context->OutstandingJobCount.Add(-1);

		// signal read done to pump jobs.
		Job.Context->ReadDoneSemaphore.Release();
	}
}


static bool ReadBackupData_EntireSection_MainThread(PippenApplyContext* Context, FileSectionContext* FileSection)
{
	if (Context->Options.RequestBackupReadFn == nullptr)
	{
		return false;
	}

	// Request the missing data from the backup source.
	uint64_t BackupReadId = Context->NextBackupReadId++;
	if (!Context->Options.RequestBackupReadFn(
		Context->Options.RequestBackupReadContextPtr,
		BackupReadId,
		FileSection->WriteBuffer,
		Context->StringTableBase + Context->PatchFiles[FileSection->FileIndex].FileNameStringTableIndex,
		FileSection->SectionOffsetInFile,
		FileSection->WriteBufferFillLevel))
	{
		return false;
	}

	FileSection->KickedBackupReads++;

	Context->BackupReadLock.Lock();
	BackupRead* Read = Context->BackupReads.PushBackZeroed();
	Read->Id = BackupReadId;
	Read->FileSection = FileSection;
	Context->BackupReadLock.Unlock();
	return true;
}

static bool ReadBackupData_Direct_MainThread(PippenApplyContext* Context, FileSectionContext* SectionContext,
	uint8_t* Destination, uint32_t Size, uint32_t SourceFileIndex, uint64_t SourceFileOffset)
{
	REPORT_CONTEXT("got direct");

	if (Context->Options.RequestBackupReadFn == nullptr)
	{
		return false;
	}

	// Request the missing data from the backup source.
	uint64_t BackupReadId = Context->NextBackupReadId++;
	if (!Context->Options.RequestBackupReadFn(
		Context->Options.RequestBackupReadContextPtr,
		BackupReadId,
		Destination,
		Context->StringTableBase + Context->PatchFiles[SourceFileIndex].FileNameStringTableIndex,
		SourceFileOffset,
		Size))
	{
		return false;
	}

	SectionContext->KickedBackupReads++;

	Context->BackupReadLock.Lock();
	BackupRead* Read = Context->BackupReads.PushBackZeroed();
	Read->Id = BackupReadId;
	Read->FileSection = SectionContext;
	Context->BackupReadLock.Unlock();
	return true;
}


enum class EInstalledImportResult : uint8_t
{
	Success,
	Waiting,
	NeedsBackup,
	Failed
};

static EInstalledImportResult ReadInstalledImportToBuffer_MainThread(
	PippenApplyContext* Context, FileSectionContext* SectionContext, uint32_t SectionIndex,
	uint8_t* Destination, uint32_t InstalledImportSize, uint32_t SourceFileIndex, uint64_t SourceFileOffset)
{
	if (SourceFileIndex >= Context->PatchMeta->NumFiles)
	{
		// Bad patch metadata - fatal error since we hash/validate the metadata.
		crash("Pippen: export source index not valid");
		return EInstalledImportResult::Failed;
	}

	//
	// If it's in our section, we read out of the state buffer directly rather than passing through
	// the exports cache.
	//
	if (SourceFileIndex == SectionContext->FileIndex &&
		SourceFileOffset >= SectionContext->SectionOffsetInFile &&
		SourceFileOffset < (SectionContext->SectionOffsetInFile + Context->PatchMeta->SectionSize))
	{
		uint64_t StateBufferOffset = SourceFileOffset - SectionContext->SectionOffsetInFile;
		if (StateBufferOffset + InstalledImportSize > SectionContext->StateBufferFillLevel)
		{
			REPORT_CONTEXT("Same-section import is too large for the section buffer! Want %'d bytes at %'llu, size is %'d",
				InstalledImportSize, StateBufferOffset, SectionContext->StateBufferFillLevel);
			return EInstalledImportResult::Failed;
		}

		memcpy(Destination, SectionContext->StateBuffer + StateBufferOffset, InstalledImportSize);
		return EInstalledImportResult::Success;
	}

	// Next - if it was in a section before us, then it's in the exports cache.
	if (SourceFileIndex < SectionContext->FileIndex ||
		(SourceFileIndex == SectionContext->FileIndex && SourceFileOffset < SectionContext->SectionOffsetInFile) // or it's in our file in a part we've already done.
	)
	{
		// Should be in the exports cache.
		ExportCacheEntry* Export = Context->ExportsCache.Find(SourceFileOffset, SourceFileIndex, InstalledImportSize);
		if (Export == nullptr)
		{
			REPORT_CONTEXT("missing export FileIndex %'d Offset %'llu Size %'d", SourceFileIndex, SourceFileOffset, InstalledImportSize);

			// Export is missing, this is the case we expect when we have a partial patch resume where we can't
			// harvest exports because the file has already been written.
			return EInstalledImportResult::NeedsBackup;
		}

		memcpy(Destination, Export->Buffer, InstalledImportSize);

		// Exports get released after writes commit.
		return EInstalledImportResult::Success;
	}

	// Here it's a read from past our current point, so we have to get the file handle and read it.

	// Concern: We patch in order, but if the file on disk isn't consistent (e.g. partial patch applied)
	// then the data we expect isn't the data we have and we don't have a way to validate until we read everything
	// and see if the hash matches new hash. I think we have to just live with this.

	OpenPatchFile* PatchFile = GetPatchFile_MainThread(Context, SourceFileIndex);
	if (!PatchFile)
	{
		// Can't open the file.. this is a full failure as even if we backup read here, we'd need
		// the file later to patch.
		return EInstalledImportResult::Failed;
	}
	
	// TODO: if we read from a file that's going to be deleted, it won't have any exports
	// but it's still needed, so if we're a resume where we for some reason need to update a file
	// early (somehow?) we'll get a crash here as the file will not have been opened.
	// 
	SectionContext->IoOutstandingCount = 1;
	SectionContext->IoSuccessCount.Store(0);
	SectionContext->IoCompleteCount.Store(0);

	//ReportFmt(*Context, "[{}]/{} Kicking install read: File {} Offset {} Size {}", 
	//	SectionIndex, 
	//	Context->StringTableBase + Context->PatchFiles[SectionContext->FileIndex].FileNameStringTableIndex, 
	//	Context->StringTableBase + Context->PatchFiles[SourceFileIndex].FileNameStringTableIndex, 
	//	SourceFileOffset, 
	//	InstalledImportSize);

	// Install reads are blocking on current sections so they are inserted at the front.
	Context->OutstandingJobCount.Add(1);
	Context->ReadJobLock.Lock();
	{
		FileReadJob* Job = Context->ReadJobs.PushFrontZeroed();
		Job->Type = READ_TYPE_INSTALLED;
		Job->Offset = SourceFileOffset;
		Job->Destination = Destination;
		Job->Count = InstalledImportSize;
		Job->SectionContext = SectionContext;
		Job->Context = Context;
		Job->FileHandle = PatchFile->Handle;
	}
	Context->ReadJobLock.Unlock();
	((PippenThreadPack*)Context->Options.ThreadPack)->ReadJobSemaphore.Release();

	return EInstalledImportResult::Waiting;
};

static void ProcessFileSection_MainThread(
	PippenApplyContext& Context, 
	FileSectionContext* FileSections,
	int32_t SectionIndex,
	PippenFileHandle OldFile,
	uint64_t CachedFileSize)
{
	FileSectionContext& SectionContext = FileSections[SectionIndex];
	tmZone(0, 0, "Section %d", SectionIndex);


	const FPippenSectionMetadata* FileSection = Context.Sections + SectionContext.SectionIndex;

	if (SectionContext.State == ESectionState::Complete)
	{
		// \todo consistency failure crash?
		crash("Pippen: evaluated a section that's already complete");
		return;
	}

	switch (SectionContext.State)
	{
	case ESectionState::Starting:
		{
			tmZone(0, 0, "Starting");
			if (SectionContext.WriteSectionSize == 0 &&
				SectionContext.ExportCount == 0)
			{
				// if we are past the end of the new file and the section has no exports
				// then we don't actually need to read or hash since we don't care about the data at all.
				//ReportFmt(Context, "[{}] no write no export", SectionIndex);
				SectionContext.State = ESectionState::Complete;
				return;
			}

			// check for unchanged/unneeded data and skip if requested.
			if (!Context.Options.ValidateUnchangedData &&
				SectionContext.ExportCount == 0 &&
				FileSection->OldHashXx64Low == FileSection->NewHashXx64Low && 
				FileSection->OldHashXx64High == FileSection->NewHashXx64High)
			{
				SectionContext.State = ESectionState::Complete;
				return;
			}

			// \todo a possibility here is if we are rewriting the entire section and it has no exports,
			// we don't actually need to read it IF WE KNOW it hasn't already been written, which we can
			// predict based on whether we'd had old or new data previously.

			// \todo this allocates even if we don't need it (i.e. it's in place and won't write)
			tmEnter(0, 0, "Alloc Write");
			SectionContext.WriteBuffer = GetSectionBuffer(&Context);
			SectionContext.WriteBufferFillLevel = SectionContext.WriteSectionSize;
			tmLeave(0);

			Context.ReadSectionCount++;

			{
				// Here we expect to be able to read some data. We might not be able to because:
				// 1 - the new file size is way smaller and we're resuming, so there's nothing to read.
				// 2 - the file has been corrupted/truncated externally.

				uint64_t FileSize = CachedFileSize;
				uint64_t MinRequiredToSucceed = MinInt32(SectionContext.ReadSectionSize, SectionContext.WriteSectionSize);

				if (MinRequiredToSucceed &&
					SectionContext.SectionOffsetInFile + MinRequiredToSucceed > FileSize)
				{
					// There's no way we can succeed, just auto-fail the section
					SectionContext.ForceBackupRead = true;
					SectionContext.State = ESectionState::WriteHash;
					return;
				}

				// If we're repairing/resuming we need to read the write buffer if it's available.
				int32_t JobSize = MaxInt32(SectionContext.ReadSectionSize, SectionContext.WriteSectionSize);
				JobSize = MinInt32(JobSize, FileSize - SectionContext.SectionOffsetInFile);

				if (JobSize > 0)
				{
					{
						tmZone(0, 0, "State alloc");
						SectionContext.StateBuffer = GetSectionBuffer(&Context);
						SectionContext.StateBufferFillLevel = JobSize;
					}

					//ReportFmt(Context, "[{}] kicking state read: {} at offset {:x}, file size {:x} w/r {:x} / {:x}", SectionIndex, JobSize, SectionContext.SectionOffsetInFile, FileSize, SectionContext.WriteSectionSize, SectionContext.ReadSectionSize);

					
					SectionContext.IoOutstandingCount = 1;
					SectionContext.IoSuccessCount.Store(0);
					SectionContext.IoCompleteCount.Store(0);

					Context.OutstandingJobCount.Add(1);
					Context.ReadJobLock.Lock();
					{
						FileReadJob* Job = Context.ReadJobs.PushBackZeroed();
						Job->Type = READ_TYPE_STATE;
						Job->Count = JobSize;
						Job->Offset = SectionContext.SectionOffsetInFile;
						Job->Destination = SectionContext.StateBuffer;
						Job->SectionContext = &SectionContext;
						Job->Context = &Context;
						Job->FileHandle = OldFile;
					}
					Context.ReadJobLock.Unlock();

					((PippenThreadPack*)Context.Options.ThreadPack)->ReadJobSemaphore.Release();

					SectionContext.State = ESectionState::ReadingState;
				}
				else
				{
					//tmZone(0, 0, "Skip");
					//ReportFmt(Context, "[{}] SKIPPING state read: {} at offset {:x}, file size {:x} w/r {:x} / {:x}", SectionIndex, JobSize, SectionContext.SectionOffsetInFile, FileSize, SectionContext.WriteSectionSize, SectionContext.ReadSectionSize);

					// \todo this seems wrong - this means we'll never do a state read if we're adding a new file
					// because its read section size will always be zero, which will screw up resumes...
					SectionContext.State = ESectionState::StateHash;
				}
			}
			return;
		}
	case ESectionState::ReadingState:
		{
			// we don't actually synchronize on this read complete, but it's possible a different completion
			// woke up the process thread and we hit this before the read thread actually posts the completion event,
			// so, atomic read.
			if (SectionContext.IoCompleteCount.Load() != SectionContext.IoOutstandingCount)
			{
				// Waiting for completion.
				return;
			}
			if (SectionContext.IoSuccessCount.Load() != SectionContext.IoOutstandingCount)
			{
				// Auto-fail the hash check.
				REPORT_CONTEXT_REF("[%d] state read failed!", SectionIndex);
				SectionContext.ForceBackupRead = true;
				SectionContext.State = ESectionState::WriteHash;
				return;
			}
			SectionContext.IoOutstandingCount = 0;

			SectionContext.State = ESectionState::StateHash;
			return;
		}
	case ESectionState::StateHash:
		{
			tmZone(0, 0, "State Hash");
			uint64_t OldHashXx64 = (uint64_t)FileSection->OldHashXx64Low | ((uint64_t)FileSection->OldHashXx64High << 32);
			uint64_t NewHashXx64 = (uint64_t)FileSection->NewHashXx64Low | ((uint64_t)FileSection->NewHashXx64High << 32);

			//ReportFmt(Context, "[{}] state hash {:16x} old={:16x} new={:16x}", SectionIndex, SectionContext.StateXxHash, OldHashXx64, NewHashXx64);

			if (Context.RepairOnly &&
				SectionContext.StateXxHash != NewHashXx64)
			{
				// Since we're a repair, no exports/imports exist - we always fall back to a backup read
				// for the full section.
				REPORT_CONTEXT_REF("[%d] repair encounted bad data!", SectionIndex);
				SectionContext.ForceBackupRead = true;
				SectionContext.State = ESectionState::WriteHash;
				return;
			}

			if (SectionContext.StateXxHash != OldHashXx64)
			{
				// We only ever do anything if we know what the data is, which means it matches old.
				if (SectionContext.StateXxHash == NewHashXx64)
				{
					// hash matches new hash - no work needs to be done.
					//ReportFmt(Context, "[{}] state hash match, skipping write", SectionIndex);

					SectionContext.State = ESectionState::Cleanup;
					return;
				}

				// Otherwise, BOTH hashes are wrong, which means it's bad data.
				// skip ahead to the write hash which will kick the backup read.
				REPORT_CONTEXT_REF("[%d] data on disk wrong!", SectionIndex);
				SectionContext.State = ESectionState::WriteHash;
				return;
			}

			SectionContext.State = ESectionState::Exports;
			return;
		}
	case ESectionState::Exports:
		{
			tmZone(0, 0, "Exports");
			// Note that OldHash will be 0 if this is an extended section, but that's the expected hash so we land here.
			// In this case there should be no exports.
			//
			const FPippenSectionMetadata::FExport* SectionExports = Context.Exports + SectionContext.ExportsIndex;

			// Unpatched -- need to read exports.
			if (SectionContext.ExportCount)
			{
				{
			
					tmZone(0, 0, "Save Exports");
					uint64_t Start = HAL.FastWallClockFn();

					uint64_t TotalExportData = 0;
					for (uint32_t ExportIndex = 0; ExportIndex < SectionContext.ExportCount; ExportIndex++)
					{
						// Reserve in our exports cache.
						tmEnter(0, 0, "Key Lookup / Insert");
						ExportCacheEntry* Entry = Context.ExportsCache.Find(
							SectionContext.SectionOffsetInFile + SectionExports[ExportIndex].OffsetInSection,
							SectionContext.FileIndex,
							SectionExports[ExportIndex].Size);
						if (!Entry)
						{
							Entry = Context.ExportsCache.Add(
								SectionContext.SectionOffsetInFile + SectionExports[ExportIndex].OffsetInSection,
								SectionContext.FileIndex,
								SectionExports[ExportIndex].Size);
						}

						tmLeave(0);

						if (Entry->WasImported)
						{
							// If this was brought in from a resume data import, then we've already processed this export
							// and shouldn't add it again, otherwise our refcount will get off.
							continue;
						}

						if (Entry->RefCount)
						{
							Entry->RefCount++;
						}
						else
						{
							Entry->RefCount = 1;
							tmEnter(0, 0, "Export Allocate");
							Entry->Buffer = malloc(SectionExports[ExportIndex].Size);
							tmLeave(0);
							TotalExportData += SectionExports[ExportIndex].Size;

							memcpy(Entry->Buffer, SectionContext.StateBuffer + SectionExports[ExportIndex].OffsetInSection, SectionExports[ExportIndex].Size);

							Context.ExportsCacheBytes += SectionExports[ExportIndex].Size;
							if (Context.ExportsCacheBytes > Context.PeakExportsCacheBytes)
							{
								Context.PeakExportsCacheBytes = Context.ExportsCacheBytes;
							}
						}
					}

					Context.TotalExportsCycles += (HAL.FastWallClockFn() - Start);

					//ReportFmt(Context, "[{}] {} exports {} bytes", SectionIndex, SectionContext.ExportCount, TotalExportData);
				}
			}
			
			// Once we've read the file and gathered the exports we can let the other threads start their
			// read and export. We just have to make sure it's in order.
			//
			uint64_t NewHashXx64 = (uint64_t)FileSection->NewHashXx64Low | ((uint64_t)FileSection->NewHashXx64High << 32);
			if (SectionContext.WriteSectionSize == 0 || // We shouldn't write if we're past the end of the file and just grabbing exports from the old file
				SectionContext.StateXxHash == NewHashXx64)
			{
				// The old data and the new data matched, or there is no new data
				//ReportFmt(Context, "[{}] in place or past end", SectionIndex);
				SectionContext.State = ESectionState::Cleanup;
				return;
			}

			// We need to ensure that we are done exporting before we release the next section,
			// and we also need to make sure that accessing the patch payloads is ordered as well. So we
			// can overlap here if we know both sections don't need to start a new payload.
			//ReportFmt(Context, "[{}] Data needs updating ({} bytes) exports were {}", SectionIndex, SectionContext.WriteSectionSize, FileSection->ExportCount);

			SectionContext.CurrentStateCurrentIndex = ~0U;
			SectionContext.CurrentStateSectionOffset = 0;
			SectionContext.State = ESectionState::Imports;
			return;
		}
		case ESectionState::Imports:
		{
			if (SectionContext.ImportCount == 0)
			{
				// Nothing to do.
				// \todo if we don't have imports are we even writing? Just skip? Should we never get here?
				SectionContext.State = ESectionState::WriteHash;
				return;
			}

			tmZone(0, 0, "Imports");

			uint32_t CurrentImportIndex = 0;
			uint32_t CurrentSectionOffset = 0;

			ImportStreamState LoopState;

			if (SectionContext.CurrentStateCurrentIndex != ~0U)
			{
				// Restore the loop state and resume.
				LoopState = SectionContext.SavedLoopState;

				CurrentImportIndex = SectionContext.CurrentStateCurrentIndex;
				CurrentSectionOffset = SectionContext.CurrentStateSectionOffset;
			}
			else
			{
				//ReportFmt(Context, "[{}] Starting Imports...", SectionIndex);
				// For first run we need to init the loop state.
				ReadImportStream(&SectionContext.ImportTypeReader, &SectionContext.ImportStream, &LoopState);
			}

			// Stash this across the loop to avoid grabbing the lock on every iteration if we have multiple.
			PayloadChunkState* PayloadChunk = nullptr;

			for (; CurrentImportIndex < SectionContext.ImportCount;)
			{
				if (CurrentSectionOffset + LoopState.ImportSize > SectionContext.WriteBufferFillLevel)
				{
					crash("Pippen: imports out of sync");
				}

				switch (LoopState.ImportType)
				{
				case EMatchSource::Memset:
				{
					memset(SectionContext.WriteBuffer + CurrentSectionOffset, LoopState.MemsetValue, LoopState.ImportSize);
					break;
				}
				case EMatchSource::InstalledData:
				{
					// We can't continue until all exports are done for sections before us.
					if (!SectionContext.HasCheckedExportsReadiness)
					{
						for (int32_t CheckSectionIndex = Context.FileCompletedSectionCount + Context.FileBaseSectionIndex; CheckSectionIndex < SectionIndex; CheckSectionIndex++)
						{
							if (FileSections[CheckSectionIndex].State <= ESectionState::Exports)
							{
								SectionContext.CurrentStateCurrentIndex = CurrentImportIndex;
								SectionContext.CurrentStateSectionOffset = CurrentSectionOffset;
								SectionContext.SavedLoopState = LoopState;
								return;
							}
						}
						SectionContext.HasCheckedExportsReadiness = true;
					}

					if (SectionContext.IoOutstandingCount)
					{
						//
						// We're waiting on our installed read to complete before advancing.
						// Should always be 1.
						if (SectionContext.IoCompleteCount.Load() != SectionContext.IoOutstandingCount)
						{
							// Still waiting...
							SectionContext.CurrentStateCurrentIndex = CurrentImportIndex;
							SectionContext.CurrentStateSectionOffset = CurrentSectionOffset;
							SectionContext.SavedLoopState = LoopState;
							return;
						}

						SectionContext.IoOutstandingCount = 0;

						if (!SectionContext.IoSuccessCount.Load())
						{
							REPORT_CONTEXT_REF("Failed to load installed import");

							// We couldn't read the installed import, retry the step forcing a backup read.
							if (!ReadBackupData_Direct_MainThread(&Context, &SectionContext, 
								SectionContext.WriteBuffer + CurrentSectionOffset,
								LoopState.ImportSize, LoopState.SourceFileIndex, LoopState.SourceFileOffset))
							{
								Context.Error = PippenApplyRunResult_Failed_BackupStart;
								SectionContext.State = ESectionState::Failed;
								return;
							}
						}
					}
					else
					{
						EInstalledImportResult Result = ReadInstalledImportToBuffer_MainThread(&Context, &SectionContext, SectionIndex,
							SectionContext.WriteBuffer + CurrentSectionOffset,
							LoopState.ImportSize, LoopState.SourceFileIndex, LoopState.SourceFileOffset);

						switch (Result)
						{
						case EInstalledImportResult::Success:
						{
							break;
						}
						case EInstalledImportResult::Waiting:
						{
							// Save our place.
							SectionContext.CurrentStateSectionOffset = CurrentSectionOffset;
							SectionContext.CurrentStateCurrentIndex = CurrentImportIndex;
							SectionContext.SavedLoopState = LoopState;
							return;
						}
						case EInstalledImportResult::NeedsBackup:
						{
							if (!ReadBackupData_Direct_MainThread(&Context, &SectionContext,
								SectionContext.WriteBuffer + CurrentSectionOffset,
								LoopState.ImportSize, LoopState.SourceFileIndex, LoopState.SourceFileOffset))
							{
								Context.Error = PippenApplyRunResult_Failed_BackupStart;
								SectionContext.State = ESectionState::Failed;
								return;
							}

							// We can continue to process imports while the backup runs.
							break;
						}
						case EInstalledImportResult::Failed:
						default:
						{
							REPORT_CONTEXT_REF("[%d] Installed Consistency", SectionIndex);
							Context.Error = PippenApplyRunResult_Failed_Consistency;
							SectionContext.State = ESectionState::Failed;
							return;
						}
						}
					}
					break;
				}
				case EMatchSource::NewData:
				{
					// We have to get patch chunks in order, so we have to wait for previous sections to be done with them
					if (!SectionContext.HasCheckedPatchChunkReadiness)
					{
						for (int32_t CheckSectionIndex = Context.FileCompletedSectionCount + Context.FileBaseSectionIndex; CheckSectionIndex < SectionIndex; CheckSectionIndex++)
						{
							if (FileSections[CheckSectionIndex].State <= ESectionState::Imports)
							{
								SectionContext.CurrentStateCurrentIndex = CurrentImportIndex;
								SectionContext.CurrentStateSectionOffset = CurrentSectionOffset;
								SectionContext.SavedLoopState = LoopState;
								return;
							}
						}
						SectionContext.HasCheckedPatchChunkReadiness = true;
						
						// If we pass imports, then we also pass exports
						SectionContext.HasCheckedExportsReadiness = true;
					}

					// Enable preloading if not already
					if (Context.NextPayloadChunkPreloadIndex == ~0U)
					{
						Context.NextPayloadChunkPreloadIndex = SectionContext.PayloadChunkIndex;
					}

					if (PayloadChunk == nullptr)
					{
						PayloadChunk = GetPayloadChunk_MainThread(&Context, SectionContext.PayloadChunkIndex);
						if (PayloadChunk == nullptr)
						{
							// We're waiting on the patch chunk to become available or otherwise fail.
							SectionContext.CurrentStateCurrentIndex = CurrentImportIndex;
							SectionContext.CurrentStateSectionOffset = CurrentSectionOffset;
							SectionContext.SavedLoopState = LoopState;
							return;
						}
					}

					uint8_t* ImportDestination = SectionContext.WriteBuffer + CurrentSectionOffset;

					uint8_t ChunkState = PayloadChunk->ChunkState.Load();
					if (ChunkState != EPayloadChunkState::Ready)
					{
						REPORT_CONTEXT_REF("Chunk index %d not ready, reports state %d", SectionContext.PayloadChunkIndex, (uint32_t)ChunkState);

						// The import is missing, we need to download the missing data from the new install.
						if (!ReadBackupData_Direct_MainThread(&Context, &SectionContext, ImportDestination,
							LoopState.ImportSize,
							SectionContext.FileIndex,
							SectionContext.SectionOffsetInFile + CurrentSectionOffset))
						{
							Context.Error = PippenApplyRunResult_Failed_BackupStart;
							SectionContext.State = ESectionState::Failed;
							return;
						}

						// Note that we still complete the import so that we advance to the next which
						// will also fail until we get through this payload chunk.
					}
					else
					{
						memcpy(
							ImportDestination, 
							Context.PayloadChunkBuffers[PayloadChunk->BufferIndex] + SectionContext.PayloadChunkDataOffset,
							LoopState.ImportSize);
					}

					SectionContext.PayloadChunkDataOffset += LoopState.ImportSize;
					if (SectionContext.PayloadChunkDataOffset >= Context.PayloadChunkMeta[SectionContext.PayloadChunkIndex].UncompressedSize)
					{
						SectionContext.PayloadChunkDataOffset = 0;
						SectionContext.PayloadChunkIndex--;
						PayloadChunk = nullptr;
					}
					break;
				} // end New
				case EMatchSource::LZ:
				{
					// We have to get patch chunks in order, so we have to wait for previous sections to be done with them
					if (!SectionContext.HasCheckedPatchChunkReadiness)
					{
						for (int32_t CheckSectionIndex = Context.FileCompletedSectionCount + Context.FileBaseSectionIndex; CheckSectionIndex < SectionIndex; CheckSectionIndex++)
						{
							if (FileSections[CheckSectionIndex].State <= ESectionState::Imports)
							{
								return;
							}
						}
						SectionContext.HasCheckedPatchChunkReadiness = true;
					}
					
					// Enable preloading if not already
					if (Context.NextPayloadChunkPreloadIndex == ~0U)
					{
						Context.NextPayloadChunkPreloadIndex = SectionContext.PayloadChunkIndex;
					}

					if (PayloadChunk == nullptr)
					{
						PayloadChunk = GetPayloadChunk_MainThread(&Context, SectionContext.PayloadChunkIndex);
						if (PayloadChunk == nullptr)
						{
							// We're waiting on the patch chunk to become available or otherwise fail.
							SectionContext.CurrentStateCurrentIndex = CurrentImportIndex;
							SectionContext.CurrentStateSectionOffset = CurrentSectionOffset;
							SectionContext.SavedLoopState = LoopState;
							return;
						}
					}

					// Source information for the lz seed we use for the decompressor.

					uint8_t* ImportDestination = SectionContext.WriteBuffer + CurrentSectionOffset;

					if (PayloadChunk->ChunkState.Load() != EPayloadChunkState::Ready)
					{
						REPORT_CONTEXT_REF("Chunk index %d not ready", SectionContext.PayloadChunkIndex);

						// The import is missing, we need to download the missing data from the new install.
						if (!ReadBackupData_Direct_MainThread(&Context, &SectionContext, ImportDestination,
							LoopState.ImportSize,
							SectionContext.FileIndex,
							SectionContext.SectionOffsetInFile + CurrentSectionOffset))
						{
							Context.Error = PippenApplyRunResult_Failed_BackupStart;
							SectionContext.State = ESectionState::Failed;
							return;
						}

						// Note that we still complete the import so that we advance to the next which
						// will also fail until we get through this payload chunk.
					}
					else
					{
						/*
							// The patch data is an lz stream that relies on the old data to seed the dictionary,
							// so they need to be contiguous for oodle to do that correctly.
							uint8_t* CompressedData = new uint8_t[ImportSize + LZSize];

							// The LZ seed data from the old install
							EInstalledImportResult Result = ReadInstalledImportToBuffer_MainThread(&Context, &SectionContext, SectionIndex,
								CompressedData,
								LZNewSize, LZSourceFileIndex, LZSourceFileOffset);

							// the LZ data from the new install
							std::memcpy(CompressedData + LZNewSize, PayloadChunk->Data.get() + SectionContext.PayloadChunkDataOffset, LZOldSize);

							// Decompress the LZ stream.
							int64_t DecompressSize = OodleLZ_Decompress(
								CompressedData, ImportSize + LZSize,
								ImportDestination, ImportSize, // output
								OodleLZ_FuzzSafe_Yes, OodleLZ_CheckCRC_No,
								OodleLZ_Verbosity_None);

							if (DecompressSize ! ImportSize)
							{
								// Failed, read backup data
							}
						*/
					}

					SectionContext.PayloadChunkDataOffset += LoopState.ImportSize;
					if (SectionContext.PayloadChunkDataOffset >= Context.PayloadChunkMeta[SectionContext.PayloadChunkIndex].UncompressedSize)
					{
						SectionContext.PayloadChunkDataOffset = 0;
						SectionContext.PayloadChunkIndex--;
						PayloadChunk = nullptr;
					}
					break;
				} // end LZ

				} // end switch type


				// Advance to the next import
				{
					CurrentSectionOffset += LoopState.ImportSize;
					CurrentImportIndex++;

					if (CurrentImportIndex < SectionContext.ImportCount)
					{
						ReadImportStream(&SectionContext.ImportTypeReader, &SectionContext.ImportStream, &LoopState);
					}
				}
			} // end each import.

			// Backup reads are never checked for completion until we complete all imports for the section. 
			if (SectionContext.KickedBackupReads)
			{ // backup read state
				if (SectionContext.CompletedBackupReads.Load() < SectionContext.KickedBackupReads)
				{
					// still waiting on backup reads.
					SectionContext.CurrentStateCurrentIndex = CurrentImportIndex;
					return;
				}

				if (SectionContext.BackupReadFailed)
				{
					Context.Error = PippenApplyRunResult_Failed_BackupRead;
					SectionContext.State = ESectionState::Failed;
					return;
				}

				SectionContext.KickedBackupReads = 0;
				SectionContext.CompletedBackupReads.Store(0);
			}

			// Once imports are done we no longer read from the state buffer
			ReleaseSectionBuffer(&Context, SectionContext.StateBuffer);
			SectionContext.StateBuffer = nullptr;

			SectionContext.State = ESectionState::WriteHash;
			return;
		}
	case ESectionState::WriteHash:
		{
			if (SectionContext.KickedBackupReads > 0)
			{
				if (SectionContext.CompletedBackupReads.Load() < SectionContext.KickedBackupReads)
				{
					// We're waiting on a download of the entire section.
					return;
				}
				if (SectionContext.BackupReadFailed)
				{
					Context.Error = PippenApplyRunResult_Failed_BackupRead;
					SectionContext.State = ESectionState::Failed;
					return;
				}
			}

			SectionContext.KickedBackupReads = 0;
			SectionContext.CompletedBackupReads.Store(0);

			if (SectionContext.ForceBackupRead)
			{
				REPORT_CONTEXT_REF("[%d] Entered WriteHash with ForceBackupRead.", SectionIndex);
				if (!ReadBackupData_EntireSection_MainThread(&Context, &SectionContext))
				{
					Context.Error = PippenApplyRunResult_Failed_BackupStart;
					SectionContext.State = ESectionState::Failed;
				}
				SectionContext.ForceBackupRead = false;
				SectionContext.SectionBackupReadAttempts++;
				return;
			}

			tmZone(0, 0, "Write Hash");
			uint64_t NewHashXx64 = (uint64_t)FileSection->NewHashXx64Low | ((uint64_t)FileSection->NewHashXx64High << 32);
			uint64_t AssembledHash = PippenApplyXxHashBuffer(SectionContext.WriteBuffer, SectionContext.WriteBufferFillLevel);
			if (AssembledHash != NewHashXx64)
			{
				REPORT_CONTEXT_REF("[%d] Bad write hash: Expected 0x%016llx, got 0x%016llx, size %'d offset 0x%016llx", SectionIndex, NewHashXx64, AssembledHash, SectionContext.WriteBufferFillLevel, SectionContext.SectionOffsetInFile);

				// The assembled section doesn't match the expected "new" hash and needs to be
				// pulled from backup. Too many failed attempts fails the patch.
				uint32_t MaxAttempts = Context.Options.MaxSectionBackupReadAttempts;
				if (SectionContext.SectionBackupReadAttempts >= MaxAttempts)
				{
					REPORT_CONTEXT_REF("[%d] Section still bad after %u whole-section backup read(s) -- backup is corrupt.",
						SectionIndex, SectionContext.SectionBackupReadAttempts);
					Context.Error = PippenApplyRunResult_BackupReadCorrupt;
					SectionContext.State = ESectionState::Failed;
					return;
				}
				if (SectionContext.SectionBackupReadAttempts)
				{
					REPORT_CONTEXT_REF("[%d] Whole-section backup read %u of %u returned bad data, retrying.",
						SectionIndex, SectionContext.SectionBackupReadAttempts, MaxAttempts);
				}

				if (!ReadBackupData_EntireSection_MainThread(&Context, &SectionContext))
				{
					Context.Error = PippenApplyRunResult_Failed_BackupStart;
					SectionContext.State = ESectionState::Failed;
					return;
				}
				SectionContext.SectionBackupReadAttempts++;

				// Otherwise we sit in this state waiting on the backup read to complete.
				return;
			}

			SectionContext.State = ESectionState::Write;
			return;
		}
	case ESectionState::Write:
		{
			// Writes must be in order, but we're allowed to queue our write after others.
			for (int32_t CheckSectionIndex = Context.FileCompletedSectionCount + Context.FileBaseSectionIndex; CheckSectionIndex < SectionIndex; CheckSectionIndex++)
			{
				if (FileSections[CheckSectionIndex].State < ESectionState::WaitingForWrite)
				{
					return;
				}
			}

			SectionContext.IoOutstandingCount = 1;
			SectionContext.IoSuccessCount.Store(0);
			SectionContext.IoCompleteCount.Store(0);

			//ReportFmt(Context, "[{}] Writing {}", SectionIndex, SectionContext.WriteSectionSize);

			Context.WriteSectionCount++;

			Context.OutstandingJobCount.Add(1);
			Context.WriteJobLock.Lock();
			{
				FileWriteJob* Job = Context.WriteJobs.PushBackZeroed();
				Job->Type = WRITE_TYPE_DATA;
				Job->Offset = SectionContext.SectionOffsetInFile;
				Job->Source = SectionContext.WriteBuffer;
				Job->Count = SectionContext.WriteSectionSize;
				Job->SectionContext = &SectionContext;
				Job->Context = &Context;
				Job->FileHandle = OldFile;
			}
			Context.WriteJobLock.Unlock();

			((PippenThreadPack*)Context.Options.ThreadPack)->WriteJobSemaphore.Release();
			SectionContext.State = ESectionState::WaitingForWrite;
			return;
		}
	case ESectionState::WaitingForWrite:
		{
			// only ever 1 outstanding
			if (!SectionContext.IoCompleteCount.Load())
			{
				return;
			}

			if (!SectionContext.IoSuccessCount.Load())
			{
				if (SectionContext.IoFailureWasDiskSpace)
				{
					// Report it as a failure to break out of the section iteration loop and
					// return to the caller, providing the opportunity to rerun the loop.
					Context.Error = PippenApplyRunResult_OutOfDiskSpace;
					SectionContext.State = ESectionState::Failed;
					return;
				}
				else
				{
					// Write failures are unrecoverable.
					Context.Error = PippenApplyRunResult_Failed_Write;
					SectionContext.State = ESectionState::Failed;
					return;
				}
			}

			Context.PatchCompletedSectionBytes += SectionContext.WriteSectionSize;
			if (Context.PatchTotalSectionBytes)
			{
				Context.PatchProgress.Store((Context.PatchCompletedSectionBytes << 11 /* mul 2048 */) / Context.PatchTotalSectionBytes);
			}
			
			SectionContext.State = ESectionState::Cleanup;
			

			
			return;
		}
	case ESectionState::Cleanup:
		{
			// Release our exports now that we've committed our write.
			{
				// Restart our import streams
				SectionContext.ImportStream.ByteStream = SectionContext.StartImportPtr;
				SectionContext.ImportTypeReader.ByteStream = SectionContext.StartTypePtr;
				SectionContext.ImportTypeReader.ReservoirLen = 0;
				SectionContext.ImportTypeReader.Reservoir = 0;

				for (uint32_t ImportIndex = 0; ImportIndex < SectionContext.ImportCount; ImportIndex++)
				{
					ImportStreamState Import;
					ReadImportStream(&SectionContext.ImportTypeReader, &SectionContext.ImportStream, &Import);

					if (Import.ImportType == EMatchSource::InstalledData)
					{
						if (Import.SourceFileIndex < SectionContext.FileIndex ||
							(Import.SourceFileIndex == SectionContext.FileIndex && Import.SourceFileOffset < SectionContext.SectionOffsetInFile) // or it's in our file in a part we've already done.
						)
						{
							ExportCacheEntry* Export = Context.ExportsCache.Find(Import.SourceFileOffset, Import.SourceFileIndex, Import.ImportSize);
							if (Export) // could be missing if we hit backup read.
							{
								// Free the export once we're done with it.
								Export->RefCount--;
								if (Export->RefCount == 0)
								{
									Context.ExportsCacheBytes -= Export->Size;
									free(Export->Buffer);
									Export->Buffer = nullptr;
									Context.ExportsCache.Remove(Export->FileOffset, Export->FromFile, Export->Size);
								}
							}
						}
					}
				}
			}

			// Probably complete unless we wait on truncates
			SectionContext.State = ESectionState::Complete;
			
			// Check if we completed any payload chunks somewhere along the line.
			if (SectionContext.CompletedPayloadChunkIndex != ~0U) // only one section can complete a chunk index
			{
				SectionContext.IoCompleteCount.Store(0);
				SectionContext.IoOutstandingCount = 0;
				SectionContext.IoSuccessCount.Store(0);

				// Mark any payload chunks we completed as pending delete.
				for (uint32_t ChunkIndex = SectionContext.CompletedPayloadChunkIndex; ChunkIndex <= SectionContext.StartedPayloadChunkIndex; ChunkIndex++)
				{
					if (Context.PayloadChunkStates[ChunkIndex].PendingDelete)
					{
						REPORT_CONTEXT_REF("Consistency failure: double pending payload chunk delete");
					}
					Context.PayloadChunkStates[ChunkIndex].PendingDelete = true;
				}

				// Truncate any payload files we touched, and delete the ones that are done.
				if (Context.Options.Truncate)
				{
					uint16_t StartFileIndex = 0;
					uint16_t EndFileIndex = 0;
					if (!GetPayloadFileForChunk(&Context, SectionContext.StartedPayloadChunkIndex, &StartFileIndex) ||
						!GetPayloadFileForChunk(&Context, SectionContext.CompletedPayloadChunkIndex, &EndFileIndex))
					{
						// Consistency failure - we've already done this once to run the patch so this can't happen, but log
						// for sanity.
						REPORT_CONTEXT_REF("Consistency failure fetching payload file indexes!");
					}
					else
					{
						//ReportFmt(Context, "Mapping {} -> {} Start {} -> {}", Context.LowestCompletedPayloadChunkIndex, EndFileIndex, Context.LowestCompletedPayloadChunkIndexSeen, StartFileIndex);

						Context.ReadJobLock.Lock();

						for (uint32_t PayloadFileIndex = StartFileIndex; PayloadFileIndex > EndFileIndex; PayloadFileIndex--)
						{
							if (Context.PayloadFiles[PayloadFileIndex].File)
							{
								SectionContext.IoOutstandingCount++;
								Context.OutstandingJobCount.Add(1);

								//ReportFmt(Context, "Deleting payload index {}", PayloadFileIndex);
								FileReadJob* Job = Context.ReadJobs.PushBackZeroed();
								Job->Type = READ_TYPE_DELETE;
								Job->SectionContext = &SectionContext;
								Job->Context = &Context;
								Job->Offset = 0;
								Job->PayloadFileIndex = PayloadFileIndex;
								Job->Count = 0;
							}
						}

						// Truncate the last file, or if we're the very last file at 0, delete it since we won't get a chance to see the above loop
						if (Context.PayloadFiles[EndFileIndex].File)
						{
							Context.OutstandingJobCount.Add(1);
							FileReadJob* Job = Context.ReadJobs.PushBackZeroed();
							Job->Context = &Context;
							Job->SectionContext = &SectionContext;
							Job->Offset = GetOffsetToPayloadChunk(&Context, EndFileIndex, SectionContext.CompletedPayloadChunkIndex);
							Job->PayloadFileIndex = EndFileIndex;
							Job->Count = 0;
							Job->FileHandle = Context.PayloadFiles[EndFileIndex].File;

							if (Job->Offset == 0 && EndFileIndex == 0)
							{
								Job->Type = READ_TYPE_DELETE;
								//ReportFmt(Context, "deleting last payload index {}", EndFileIndex);
							}
							else
							{
								Job->Type = READ_TYPE_TRUNCATE;
								//ReportFmt(Context, "[{}] truncating payload index {} to {}", SectionIndex, EndFileIndex, Job.Offset);
							}

							SectionContext.IoOutstandingCount++;
							
						}

						Context.ReadJobLock.Unlock();
						((PippenThreadPack*)Context.Options.ThreadPack)->ReadJobSemaphore.Release();

						if (SectionContext.IoOutstandingCount)
						{
							//ReportFmt(Context, "[{}] waiting for {} truncs", SectionIndex, SectionContext.IoOutstandingCount);
							SectionContext.State = ESectionState::WaitingForTruncates;
						}
					}
				}
			}

			return;
		}
	case ESectionState::WaitingForTruncates:
		{
			// This state mostly exists so we don't finish the patch and shut down while truncs/delets are still
			// pending.
			if (SectionContext.IoCompleteCount.Load() != SectionContext.IoOutstandingCount)
			{
				return;
			}

			//ReportFmt(Context, "[{}] Caught trunc done", SectionIndex);

			// We don't particularly care about the failure modes as the worst that happens is we don't have all our
			// disk space, but we should warn about them.
			if (SectionContext.IoSuccessCount.Load() != SectionContext.IoOutstandingCount)
			{
				REPORT_CONTEXT_REF("Some truncation/deletes failed: %d of %d succeeded", SectionContext.IoSuccessCount.Load(), SectionContext.IoOutstandingCount);
			}
			SectionContext.State = ESectionState::Complete;
			return;
		}

	default:
	{
		// error! redo the section? Fail the patch?
	}
	}

	// \todo reused allocation across sections?
}

static BackupRead* BackupReadLowerBound(PODVector<BackupRead>* BackupReads, uint64_t LookingForId)
{
	BackupRead* Base = BackupReads->Data;
	uint32_t Limit = BackupReads->Count;

	while (Limit > 0) 
	{
		uint32_t Midpoint = Limit / 2; 
		BackupRead* Check = Base + Midpoint; 
		if (Check->Id < LookingForId) 
		{
			Base = Check + 1;
			Limit -= Midpoint + 1;
		}
		else
		{
			Limit = Midpoint;
		}
	}
	return Base;
}

bool PippenApplyPostBackupReadResult(HPIPPENAPPLY Handle, uint64_t ReadId, bool Succeeded)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return false;
	}
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context)
	{
		return false;
	}

	{
		Context->BackupReadLock.Lock();

		BackupRead* Read = BackupReadLowerBound(&Context->BackupReads, ReadId);
		if (Read == Context->BackupReads.End() ||
			Read->Id != ReadId)
		{
			Context->BackupReadLock.Unlock();
			// Invalid Id they passed us
			return false;
		}

		FileSectionContext* FileSection = Read->FileSection;

		if (!Succeeded)
		{
			FileSection->BackupReadFailed = true;
		}
		FileSection->CompletedBackupReads.Add(1);
		Context->BackupReads.RemoveAtItem(Read);
		Context->BackupReadLock.Unlock();
	}

	Context->ReadDoneSemaphore.Release();
	
	return true;
}

HPIPPENTHREADPACK PippenThreadPackCreate(PippenThreadPackParameters InOptions)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return nullptr;
	}

	// Even if the results are zero, we should still support it.
	PippenThreadPack* ThreadPack = MallocZ<PippenThreadPack>();

	ThreadPack->Options = InOptions;

	ThreadPack->ReferenceCount.Store(1);

	ThreadPack->Threads = MallocZArray<void*>(1 + InOptions.ReadThreads + InOptions.ProcessThreads);

	bool Succeeded = true;
	uint8_t Count = 0;
	for (int32_t i = 0; Succeeded && i < InOptions.ReadThreads; i++)
	{
		ThreadPack->Threads[Count] = HAL.CreateThreadFn(InOptions.ThreadUserPtr, ReadThreadFn, ThreadPack);
		Succeeded = ThreadPack->Threads[Count] != nullptr;
		Count++;
	}
	for (int32_t i = 0; Succeeded && i < InOptions.ProcessThreads; i++)
	{
		ThreadPack->Threads[Count] = HAL.CreateThreadFn(InOptions.ThreadUserPtr, PayloadChunkProcessThreadFn, ThreadPack);
		Succeeded = ThreadPack->Threads[Count] != nullptr;
		Count++;
	}
	if (Succeeded)
	{
		ThreadPack->Threads[Count] = HAL.CreateThreadFn(InOptions.ThreadUserPtr, WriteThreadFn, ThreadPack);
		Succeeded = ThreadPack->Threads[Count] != nullptr;
		Count++;
	}

	if (!Succeeded)
	{
		// Wake and join whatever threads started.
		ThreadPack->CloseThreads.Store(true);
		ThreadPack->ReadJobSemaphore.ReleaseCount(InOptions.ReadThreads);
		ThreadPack->WriteJobSemaphore.Release();
		ThreadPack->ProcessJobSemaphore.ReleaseCount(InOptions.ProcessThreads);

		for (uint8_t i = 0; i < Count; i++)
		{
			if (ThreadPack->Threads[i])
			{
				HAL.JoinThreadFn(InOptions.ThreadUserPtr, ThreadPack->Threads[i]);
			}
		}

		free(ThreadPack->Threads);
		free(ThreadPack);
		return nullptr;
	}

	return ThreadPack;
}

void PippenThreadPackDestroy(HPIPPENTHREADPACK Handle)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return;
	}
	PippenThreadPack* ThreadPack = (PippenThreadPack*)Handle;
	if (ThreadPack)
	{
		if (ThreadPack->ReferenceCount.Add(-1) == 1)
		{
			ThreadPack->CloseThreads.Store(true);
			ThreadPack->ReadJobSemaphore.ReleaseCount(ThreadPack->Options.ReadThreads);
			ThreadPack->WriteJobSemaphore.Release();
			ThreadPack->ProcessJobSemaphore.ReleaseCount(ThreadPack->Options.ProcessThreads);

			// Wait for completion.
			uint8_t TotalThreads = 1 + ThreadPack->Options.ReadThreads + ThreadPack->Options.ProcessThreads;
			for (uint8_t i=0; i<TotalThreads; i++)
			{
				HAL.JoinThreadFn(ThreadPack->Options.ThreadUserPtr, ThreadPack->Threads[i]);
			}
			free(ThreadPack->Threads);
			free(ThreadPack);
		}
	}
}

static void PippenThreadPackRegisterContext(PippenApplyContext* Context)
{
	((PippenThreadPack*)Context->Options.ThreadPack)->ContextsMutex.Lock();
	Context->NextContextInThreadPack = ((PippenThreadPack*)Context->Options.ThreadPack)->Contexts;
	((PippenThreadPack*)Context->Options.ThreadPack)->Contexts = Context;
	((PippenThreadPack*)Context->Options.ThreadPack)->ContextsMutex.Unlock();
}

static void PippenThreadPackRemoveContext(PippenApplyContext* Context)
{
	((PippenThreadPack*)Context->Options.ThreadPack)->ContextsMutex.Lock();
	PippenApplyContext* Previous = nullptr;
	PippenApplyContext* Current = ((PippenThreadPack*)Context->Options.ThreadPack)->Contexts;
	for (;;)
	{
		if (Current == Context)
		{
			if (Previous)
			{
				Previous->NextContextInThreadPack = Context->NextContextInThreadPack;
			}
			else
			{
				((PippenThreadPack*)Context->Options.ThreadPack)->Contexts = Context->NextContextInThreadPack;
			}
			break;
		}
		Previous = Current;
		Current = Current->NextContextInThreadPack;

		if (Current == nullptr)
		{
			crash("couldn't find context in thread pack");
			break;
		}
	}
	((PippenThreadPack*)Context->Options.ThreadPack)->ContextsMutex.Unlock();
}


void PippenApplyContext::Destroy()
{
	free(InstallDirectory);
	free(PayloadBaseFileName);

	// \todo debug check - did we release all our buffers.
	if (AllocatedSectionBuffers.Count != AvailableSectionBuffers.Count)
	{
		Report(Options.LogContextPtr, "Bad section count consistency - normal on errors");
	}

	for (uint32_t i = 0; i < AllocatedSectionBuffers.Count; i++)
	{
		free(AllocatedSectionBuffers.Data[i]);
	}
	AllocatedSectionBuffers.Destroy();
	AvailableSectionBuffers.Destroy();

	for (ExportCacheEntry* Entry = ExportsCache.First(); Entry; Entry = ExportsCache.Next(Entry))
	{
		free(Entry->Buffer);
	}
	ExportsCache.Destroy();

	if (Options.ThreadPack)
	{
		if (DidAddToThreadPack)
		{
			PippenThreadPackRemoveContext(this);
		}
		if (ThreadPackReferenceTaken)
		{
			PippenThreadPackDestroy(Options.ThreadPack);
			Options.ThreadPack = nullptr;
		}
	}
	

	for (uint32_t i=0; i<ReadJobs.Count; i++)
	{
		free(ReadJobs.Data[i].Data);
	}
	ReadJobs.Destroy();
	WriteJobs.Destroy();


	for (uint32_t i=0; i<PayloadChunkJobs.Count; i++)
	{
		free(PayloadChunkJobs.Data[i].Data);
	}
	PayloadChunkJobs.Destroy();

	for (uint32_t i=0; i<WorkingPayloadChunkCount; i++)
	{
		if (PayloadChunkBuffers[i])
		{
			free(PayloadChunkBuffers[i]);
			PayloadChunkBuffers[i] = nullptr;
		}
	}

	if (PatchMeta && PayloadFiles)
	{
		for (uint32_t i = 0; i < PatchMeta->PayloadFileCount; i++)
		{
			if (PayloadFiles[i].File)
			{
				HAL.FileCloseFn(Options.FileContextPtr, PayloadFiles[i].File);
			}
		}
	}
	free(PayloadFiles);
	PayloadFiles = 0;

	free(FileSectionsContexts);
	FileSectionsContexts = 0;

	free(PayloadChunkStates);
	PayloadChunkStates = nullptr;

	for (uint32_t i = 0; i < OpenFiles.Count; i++)
	{
		if (OpenFiles.Data[i].Handle)
		{
			HAL.FileCloseFn(Options.FileContextPtr, OpenFiles.Data[i].Handle);
		}
	}
	OpenFiles.Destroy();

	free(PatchMetaBuffer);
	PatchMetaBuffer = 0;
}


static PippenApplyCreateResult PippenOpenContext(const char* InPatchFilename, const PippenApplyCreateParameters& InOptions, PippenApplyContext** OutContext)
{
	tmFunction(0, 0);

	if (HAL.FileOpenFn == nullptr ||
		HAL.FileDeleteFn == nullptr ||
		HAL.FileCloseFn == nullptr ||
		HAL.FileSizeFn == nullptr ||
		HAL.FileReadAtFn == nullptr ||
		HAL.FileWriteAtFn == nullptr ||
		HAL.FileTruncateFn == nullptr)
	{
		return PippenApplyCreateResult_InvalidParameters;
	}

	// We need to break up the output file into sections that we evaluate in order to try and linearize
	// the read/writes as much as possible.
	PippenFileHandle MainPatchFileHandle = HAL.FileOpenFn(InOptions.FileContextPtr, InPatchFilename, PippenFileOpenExisting, true, false, nullptr);
	if (!MainPatchFileHandle)
	{
		return PippenApplyCreateResult_OpenFailed;
	}

	PippenApplyCreateResult Result = PippenApplyCreateResult_Success;

	PippenMetadataHeader Header;
	if (Result == PippenApplyCreateResult_Success && 
		!HAL.FileReadAtFn(InOptions.FileContextPtr, MainPatchFileHandle, (uint8_t*)&Header, sizeof(Header), 0))
	{
		Result = PippenApplyCreateResult_IOFailed;
	}

	if (Result == PippenApplyCreateResult_Success)
	{
		if (Header.Magic != PIPH_MAGIC ||
			Header.Version != CurrentMetadataVersion ||
			Header.CompressedHeaderSize > 0x7fff'ffffu)
		{
			Result = PippenApplyCreateResult_InvalidFile;
		}
	}

	uint8_t* EncryptedMeta = nullptr;
	
	if (Result == PippenApplyCreateResult_Success)
	{
		EncryptedMeta = (uint8_t*)malloc(Header.CompressedHeaderSize);
		if (!HAL.FileReadAtFn(InOptions.FileContextPtr, MainPatchFileHandle, EncryptedMeta, Header.CompressedHeaderSize, sizeof(Header)))
		{
			Result = PippenApplyCreateResult_IOFailed;
			free(EncryptedMeta);
			EncryptedMeta = nullptr;
		}
	}

	// No longer need the file.
	if (MainPatchFileHandle)
	{
		HAL.FileCloseFn(InOptions.FileContextPtr, MainPatchFileHandle);
		MainPatchFileHandle = nullptr;
	}

	uint8_t* CompressedMeta = nullptr;
	if (Result == PippenApplyCreateResult_Success)
	{
		if (Header.Flags & PippenMetadataFlag_Encrypted)
		{
			tmZone(0, 0, "Decrypt");
			CompressedMeta = (uint8_t*)malloc(Header.CompressedHeaderSize);

			EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();

			bool DecryptOk = ctx != nullptr;

			if (DecryptOk &&
				!EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, InOptions.EncryptionKey, (uint8_t*)Header.GcmIV))
			{
				DecryptOk = false;
			}

			int32_t DeBytes = 0;
			if (DecryptOk &&
				!EVP_DecryptUpdate(ctx, CompressedMeta, &DeBytes, EncryptedMeta, Header.CompressedHeaderSize))
			{
				DecryptOk = false;
			}

			free(EncryptedMeta);
			EncryptedMeta = nullptr;
			
			if (DecryptOk &&
				!EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, Header.GcmAuthTag))
			{
				DecryptOk = false;
			}

			int32_t FinalBytes = 0;
			if (DecryptOk &&
				!EVP_DecryptFinal(ctx, CompressedMeta + DeBytes, &FinalBytes))
			{
				DecryptOk = false;
			}

			if (ctx)
			{
				EVP_CIPHER_CTX_free(ctx);
			}

			if (!DecryptOk)
			{
				Result = PippenApplyCreateResult_DecryptionFailed;
			}
		}
		else
		{
			tmZone(0, 0, "Hash");
			// We hash the metadata to verify integrity so we can crash when things are unexpected during processing
			// and know it's because of memory thrashes or other "all bets are off" scenarios.
			uint64_t MetadataHash = PippenApplyXxHashBuffer(EncryptedMeta, Header.CompressedHeaderSize);

			// We pack the hash into the encryption auth tag.
			uint64_t ValidHash = ((uint64_t)Header.GcmAuthTag[1]) << 32 | (Header.GcmAuthTag[0]);

			if (ValidHash != MetadataHash)
			{
				Result =  PippenApplyCreateResult_InvalidFile;
			}

			CompressedMeta = EncryptedMeta;
			EncryptedMeta = nullptr;
		}
	}

	PippenApplyContext* Context = nullptr;

	if (Result == PippenApplyCreateResult_Success)
	{
		Context = MallocZ<PippenApplyContext>();
		Context->Init();

		Context->RepairOnly = InOptions.RepairOnly;
		if (!Context->RepairOnly)
		{
			Context->RepairOnly = (Header.Flags & PippenMetadataFlag_Repair) ? true : false;
		}
		Context->Encrypted = (Header.Flags & PippenMetadataFlag_Encrypted) ? true : false;
		Context->Options = InOptions;
		Context->PatchHeader = Header;

		if (Context->RepairOnly)
		{
			// Don't let users disable this for a repair patch.
			Context->Options.ValidateUnchangedData = true;
		}

		// A section that fails its hash always gets at least one whole-section backup read.
		if (Context->Options.MaxSectionBackupReadAttempts == 0)
		{
			Context->Options.MaxSectionBackupReadAttempts = 1;
		}

		Context->PayloadBaseFileName = AllocatePayloadBaseFileName(InPatchFilename);

		Context->PatchMetaBuffer = (uint8_t*)malloc(Header.UncompressedHeaderSize);
		tmEnter(0, 0, "Decompress");
		if (!OodleLZ_Decompress(CompressedMeta, Header.CompressedHeaderSize, Context->PatchMetaBuffer, Header.UncompressedHeaderSize))
		{
			Result = PippenApplyCreateResult_InvalidFile;
		}
		tmLeave(0);
	}

	free(CompressedMeta);
	CompressedMeta = nullptr;

	if (Result == PippenApplyCreateResult_Success)
	{
		if (Header.UncompressedHeaderSize < sizeof(PippenMetadata))
		{
			Result = PippenApplyCreateResult_InvalidFile;
		}
	}

	if (Result == PippenApplyCreateResult_Success)
	{
		Context->PatchMeta = (PippenMetadata*)Context->PatchMetaBuffer;
		if (Context->PatchMeta->Magic != PIPM_MAGIC)
		{
			Context->PatchMeta = nullptr;
			Result = PippenApplyCreateResult_InvalidFile;
		}
	}

	if (Result == PippenApplyCreateResult_Success &&
		(Context->PatchMeta->SectionSize == 0 || Context->PatchMeta->SectionSize > 0x7fff'ffffu))
	{
		Result = PippenApplyCreateResult_InvalidFile;
	}

	if (Result == PippenApplyCreateResult_Success)
	{
		auto AlignUpPtr = [](const void* Ptr, size_t Advance)
		{
			size_t AlignedAdvance = (Advance + 7) & ~7;
			return (void*)((uint64_t)Ptr + AlignedAdvance);
		};
		Context->PatchFiles = (PippenFileInfo*)AlignUpPtr(Context->PatchMeta, sizeof(PippenMetadata) * 1);
		Context->PayloadFileChunkCounts = (uint32_t*)AlignUpPtr(Context->PatchFiles, sizeof(PippenFileInfo) * Context->PatchMeta->NumFiles);
		Context->StringTableBase = (char*)AlignUpPtr(Context->PayloadFileChunkCounts, sizeof(uint32_t) * Context->PatchMeta->PayloadFileCount);
		Context->Sections = (FPippenSectionMetadata*)AlignUpPtr(Context->StringTableBase, Context->PatchMeta->FilenameStringsLen);

		{
			uint64_t SectionCount = 0;
			for (uint32_t FileIndex = 0; FileIndex < Context->PatchMeta->NumFiles; FileIndex++)
			{
				uint64_t OldFileSectionCount = DivideAndRoundUp(Context->PatchFiles[FileIndex].OldFileSize, (uint64_t)Context->PatchMeta->SectionSize);
				uint64_t NewFileSectionCount = DivideAndRoundUp(Context->PatchFiles[FileIndex].NewFileSize, (uint64_t)Context->PatchMeta->SectionSize);
				uint64_t FileSectionCount = MaxUInt64(OldFileSectionCount, NewFileSectionCount);

				SectionCount += FileSectionCount;
			}
	
			Context->ImportCounts = (uint8_t*)AlignUpPtr(Context->Sections, sizeof(FPippenSectionMetadata) * SectionCount);
			Context->ExportCounts = (uint8_t*)AlignUpPtr(Context->ImportCounts, Context->PatchMeta->NumImportCounts);
			Context->ImportTypeStream = (uint8_t*)AlignUpPtr(Context->ExportCounts, Context->PatchMeta->NumExportCounts);
			Context->ImportByteStream = (uint8_t*)AlignUpPtr(Context->ImportTypeStream, Context->PatchMeta->ImportTypeLen);
			Context->Exports = (FPippenSectionMetadata::FExport*)AlignUpPtr(Context->ImportByteStream, Context->PatchMeta->ImportBytesLen);
			Context->PayloadChunkMeta = (PippenPatchDataChunkMetadata*)AlignUpPtr(Context->Exports, sizeof(FPippenSectionMetadata::FExport) * Context->PatchMeta->TotalExports);
		}

		uint64_t MetaBegin = (uint64_t)Context->PatchMetaBuffer;
		uint64_t MetaEnd = MetaBegin + Header.UncompressedHeaderSize;
		uint64_t PayloadChunkMetaEnd = (uint64_t)Context->PayloadChunkMeta +
			(uint64_t)Context->PatchMeta->PatchDataChunkCount * sizeof(PippenPatchDataChunkMetadata);
		if (MetaEnd < MetaBegin ||
			(uint64_t)Context->PatchMeta < MetaBegin || (uint64_t)Context->PatchMeta > MetaEnd ||
			(uint64_t)Context->PatchFiles < MetaBegin || (uint64_t)Context->PatchFiles > MetaEnd ||
			(uint64_t)Context->PayloadFileChunkCounts < MetaBegin || (uint64_t)Context->PayloadFileChunkCounts > MetaEnd ||
			(uint64_t)Context->StringTableBase < MetaBegin || (uint64_t)Context->StringTableBase > MetaEnd ||
			(uint64_t)Context->Sections < MetaBegin || (uint64_t)Context->Sections > MetaEnd ||
			(uint64_t)Context->ImportCounts < MetaBegin || (uint64_t)Context->ImportCounts > MetaEnd ||
			(uint64_t)Context->ExportCounts < MetaBegin || (uint64_t)Context->ExportCounts > MetaEnd ||
			(uint64_t)Context->ImportTypeStream < MetaBegin || (uint64_t)Context->ImportTypeStream > MetaEnd ||
			(uint64_t)Context->ImportByteStream < MetaBegin || (uint64_t)Context->ImportByteStream > MetaEnd ||
			(uint64_t)Context->Exports < MetaBegin || (uint64_t)Context->Exports > MetaEnd ||
			(uint64_t)Context->PayloadChunkMeta < MetaBegin || (uint64_t)Context->PayloadChunkMeta > MetaEnd ||
			PayloadChunkMetaEnd < (uint64_t)Context->PayloadChunkMeta || PayloadChunkMetaEnd > MetaEnd)
		{
			Result = PippenApplyCreateResult_InvalidFile;
		}
	}

	// Pre-create all the file sections to set up the plan.
	if (Result == PippenApplyCreateResult_Success)
	{
		tmZone(0, 0, "Section Setup");
		Context->PatchTotalSectionBytes = 0;
		Context->PatchTotalSections = 0;
		for (uint32_t FileIndex = 0; FileIndex < Context->PatchMeta->NumFiles; FileIndex++)
		{
			Context->PatchTotalSections += Context->PatchFiles[FileIndex].SectionCount;
			Context->PatchTotalSectionBytes += Context->PatchFiles[FileIndex].NewFileSize;
		}

		Context->FileSectionsContexts = MallocZArray<FileSectionContext>(Context->PatchTotalSections);
		for (uint32_t i = 0; i < Context->PatchTotalSections; i++)
		{
			Context->FileSectionsContexts[i].Init();
		}

		uint32_t CurrentSectionIndex = 0;
		uint32_t CurrentExportIndex = 0;
		uint32_t CurrentImportsCountIndex = 0;
		uint32_t CurrentExportsCountIndex = 0;

		uint32_t CurrentPatchChunk_Index = Context->PatchMeta->PatchDataChunkCount - 1;
		uint32_t CurrentPatchChunk_DataOffset = 0;
		uint32_t CurrentPatchChunk_ImportIndex = 0;

		const uint8_t* CurrentTypeStream = Context->ImportTypeStream;
		const uint8_t* CurrentByteStream = Context->ImportByteStream;

		uint32_t CurrentPatchChunk_DataCount = Context->PatchMeta->PatchDataChunkCount ? Context->PayloadChunkMeta[CurrentPatchChunk_Index].UncompressedSize : 0;
		uint32_t CurrentPatchChunk_ImportCount = Context->PatchMeta->PatchDataChunkCount ? Context->PayloadChunkMeta[CurrentPatchChunk_Index].ImportsInThisChunk : 0;

		for (uint32_t FileIndex = 0; 
			Result == PippenApplyCreateResult_Success && FileIndex < Context->PatchMeta->NumFiles; 
			FileIndex++)
		{
			uint8_t ImportsByteWidth = Context->PatchFiles[FileIndex].ImportsByteWidth;
			uint32_t ImportBytesMask = MakeMask32(ImportsByteWidth);

			uint8_t ExportsByteWidth = Context->PatchFiles[FileIndex].ExportsByteWidth;
			uint32_t ExportBytesMask = MakeMask32(ExportsByteWidth);

			for (uint32_t FileSectionIndex = 0; 
				Result == PippenApplyCreateResult_Success && FileSectionIndex < Context->PatchFiles[FileIndex].SectionCount; 
				FileSectionIndex++, CurrentSectionIndex++)
			{
				const FPippenSectionMetadata* FileSection = Context->Sections + CurrentSectionIndex;

				uint64_t SectionOffsetInFile = FileSectionIndex * (uint64_t)Context->PatchMeta->SectionSize;

				FileSectionContext* SectionContext = Context->FileSectionsContexts + CurrentSectionIndex;
				SectionContext->SectionOffsetInFile = SectionOffsetInFile;

				memcpy(&SectionContext->ImportCount, Context->ImportCounts + CurrentImportsCountIndex, 4);
				SectionContext->ImportCount &= ImportBytesMask;
				CurrentImportsCountIndex += ImportsByteWidth;

				memcpy(&SectionContext->ExportCount, Context->ExportCounts + CurrentExportsCountIndex, 4);
				SectionContext->ExportCount &= ExportBytesMask;
				CurrentExportsCountIndex += ExportsByteWidth;

				//ReportFmt(Context, "OpenContext Section {} ImportCount {} ExportCount {}", CurrentSectionIndex, SectionContext->ImportCount, SectionContext->ExportCount);

				// Anything other than the last section is full SectionSize.
				int32_t WriteSectionSize = 0;
				if (Context->PatchFiles[FileIndex].NewFileSize >= SectionOffsetInFile)
				{
					// We can cast since SectionSize is < int32_t
					WriteSectionSize = MinInt32(Context->PatchFiles[FileIndex].NewFileSize - SectionOffsetInFile, (uint64_t)Context->PatchMeta->SectionSize);
				}
				SectionContext->WriteSectionSize = WriteSectionSize;

				SectionContext->ReadSectionSize = 0;
				if (Context->PatchFiles[FileIndex].OldFileSize > SectionOffsetInFile)
				{
					SectionContext->ReadSectionSize = MinInt32(Context->PatchFiles[FileIndex].OldFileSize - SectionOffsetInFile, (uint64_t)Context->PatchMeta->SectionSize);
				}

				SectionContext->FileIndex = FileIndex;
				SectionContext->SectionIndex = CurrentSectionIndex;
				SectionContext->ExportsIndex = CurrentExportIndex;

				SectionContext->StartTypePtr = CurrentTypeStream;
				SectionContext->ImportTypeReader.ByteStream = CurrentTypeStream;
				uint32_t TypeBits = 2 * SectionContext->ImportCount;
				uint32_t TypeBytes = ((TypeBits + 7) & ~7) / 8;
				CurrentTypeStream += TypeBytes;

				InitImportStream(Context->PatchFiles + FileIndex, CurrentByteStream, &SectionContext->ImportStream);
				CurrentByteStream += FileSection->ByteStreamLength;
				SectionContext->StartImportPtr = SectionContext->ImportStream.ByteStream;

				SectionContext->PayloadChunkIndex = CurrentPatchChunk_Index;
				SectionContext->PayloadChunkDataOffset = CurrentPatchChunk_DataOffset;
				
				if (!Context->RepairOnly)
				{
					// Repair only patches have no payload files so we shouldn't bother setting up patch data offsets.
					PippenBitReader RepairTypeReader = SectionContext->ImportTypeReader;
					PippenImportStreamReader RepairImportReader = SectionContext->ImportStream;

					SectionContext->StartedPayloadChunkIndex = CurrentPatchChunk_Index;

					bool UsedPayload = false;
					for (uint32_t ImportIndex = 0; ImportIndex < SectionContext->ImportCount; ImportIndex++)
					{
						ImportStreamState State;
						ReadImportStream(&RepairTypeReader, &RepairImportReader, &State);

						//ReportFmt(Context, "    Import {} Size {} Type {} FI {} FO {}", ImportIndex, State.ImportSize, State.ImportType, State.SourceFileIndex, State.SourceFileOffset);

						uint32_t PatchDataNeeded = 0;
						if (State.ImportType == EMatchSource::LZ)
						{
							PatchDataNeeded = State.LZNewSize;
						}
						else if (State.ImportType == EMatchSource::NewData)
						{
							PatchDataNeeded = State.ImportSize;
						}
						
						// Don't touch the patch chunk state if we don't need it.
						if (PatchDataNeeded == 0)
						{
							continue;
						}

						UsedPayload = true;

						if (CurrentPatchChunk_ImportIndex >= CurrentPatchChunk_ImportCount)
						{
							Result = PippenApplyCreateResult_InvalidFile;
							break;
						}

						CurrentPatchChunk_DataOffset += PatchDataNeeded;
						if (CurrentPatchChunk_DataOffset > CurrentPatchChunk_DataCount)
						{
							Result = PippenApplyCreateResult_InvalidFile;
							break;
						}

						CurrentPatchChunk_ImportIndex++;

						if (CurrentPatchChunk_ImportIndex >= CurrentPatchChunk_ImportCount)
						{
							SectionContext->CompletedPayloadChunkIndex = CurrentPatchChunk_Index;
							CurrentPatchChunk_Index--;
							CurrentPatchChunk_DataOffset = 0;
							CurrentPatchChunk_ImportIndex = 0;
							CurrentPatchChunk_ImportCount = 0;
							CurrentPatchChunk_DataCount = 0;

							if (CurrentPatchChunk_Index < Context->PatchMeta->PatchDataChunkCount)
							{
								CurrentPatchChunk_ImportCount = Context->PayloadChunkMeta[CurrentPatchChunk_Index].ImportsInThisChunk;
								CurrentPatchChunk_DataCount = Context->PayloadChunkMeta[CurrentPatchChunk_Index].UncompressedSize;
							}
						}
					}

					if (!UsedPayload)
					{
						SectionContext->StartedPayloadChunkIndex = ~0U;
					}
				} // end if not repair only

				CurrentExportIndex += SectionContext->ExportCount;

			} // end for each section in the file.
		} // end for each file in the patch
	}

	if (Result == PippenApplyCreateResult_Success)
	{
		for (uint32_t i = 0; i < WorkingPayloadChunkCount; i++)
		{
			Context->PayloadChunkBufferOwners[i] = ~0U;
		}
	
		Context->PayloadChunkStates = MallocZArray<PayloadChunkState>(Context->PatchMeta->PatchDataChunkCount);
		for (uint32_t ChunkIndex = 0; ChunkIndex < Context->PatchMeta->PatchDataChunkCount; ChunkIndex++)
		{
			Context->PayloadChunkStates[ChunkIndex].ChunkState.Store(EPayloadChunkState::Available);
			Context->PayloadChunkStates[ChunkIndex].PendingDelete = false;
		}

		// Fill out the patch payload file metadata
		{
			Context->PayloadFiles = MallocZArray<PayloadFileContext>(Context->PatchMeta->PayloadFileCount);

			uint32_t RunningChunkCount = 0;
			for (uint32_t PayloadFileIndex = 0; PayloadFileIndex < Context->PatchMeta->PayloadFileCount; PayloadFileIndex++)
			{
				Context->PayloadFiles[PayloadFileIndex].StartChunkIndex = RunningChunkCount;
				RunningChunkCount += Context->PayloadFileChunkCounts[PayloadFileIndex];
				Context->PayloadFiles[PayloadFileIndex].EndChunkIndex = RunningChunkCount;
				Context->PayloadFiles[PayloadFileIndex].InitialFileSize = 0;
				for (uint32_t ChunkIndex = Context->PayloadFiles[PayloadFileIndex].StartChunkIndex;
					ChunkIndex < Context->PayloadFiles[PayloadFileIndex].EndChunkIndex;
					ChunkIndex++)
				{
					Context->PayloadFiles[PayloadFileIndex].InitialFileSize += Context->PayloadChunkMeta[ChunkIndex].CompressedSize;
					Context->PayloadChunkStates[ChunkIndex].PayloadFileIndex = PayloadFileIndex;
				}
			}
		}
	}

	if (Result != PippenApplyCreateResult_Success)
	{
		if (Context)
		{
			Context->Destroy();
			free(Context);
			Context = nullptr;
		}
	}

	*OutContext = Context;
	return Result;
}

struct PippenSaveResumeHeader
{
	uint32_t Magic; // 'PIPR'
	uint32_t XxHash;
	uint64_t Count;
	uint64_t SizeIncludingHeader;

	// This is the auth tag for the pippen file that created the resume data. It must match for the resume data to be valid.
	uint32_t MetadataGcmAuthTag[4];
};
struct PippenSaveResumeBOLEntry
{
	uint32_t FileOffsetLow, FileOffsetHigh;
	uint32_t FromFile;
	uint32_t Size;
	uint32_t RefCount;
};

void PippenGetDefaultApplyCreateParameters(PippenApplyCreateParameters* OutOptions)
{
	if (OutOptions)
	{
		memset(OutOptions, 0, sizeof(PippenApplyCreateParameters));
		OutOptions->MaxOutstandingSections = 8;
		OutOptions->ValidateUnchangedData = true;
		OutOptions->MaxSectionBackupReadAttempts = 3;
		
		PippenGetDefaultThreadPackParameters(&OutOptions->ThreadOptions);
	}
}

void PippenGetDefaultThreadPackParameters(PippenThreadPackParameters* OutOptions)
{
	if (OutOptions)
	{
		memset(OutOptions, 0, sizeof(PippenThreadPackParameters));
		OutOptions->ReadThreads = 2;
		OutOptions->ProcessThreads = 4;
	}
}

/*
	Create a new Pippen context for installing/patching.
*/
PippenApplyCreateResult PippenApplyCreate(
	const char* InInstallDirectory, 
	const char* InPatchFilename, 
	const PippenApplyCreateParameters* InOptions,
	HPIPPENAPPLY* OutContext
)
{
	tmFunction(0, 0);

	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return PippenApplyCreateResult_InvalidParameters;
	}
	if (InOptions == nullptr ||
		OutContext == nullptr ||
		InInstallDirectory == nullptr ||
		InPatchFilename == nullptr)
	{
		return PippenApplyCreateResult_InvalidParameters;
	}

	*OutContext = nullptr;

	PippenApplyContext* Context;
	PippenApplyCreateResult Result = PippenOpenContext(InPatchFilename, *InOptions, &Context);
	if (Result != PippenApplyCreateResult_Success)
	{
		return Result;
	}

	Context->InstallDirectory = Strdup(InInstallDirectory);

	if (InOptions->ResumeData)
	{
		tmZone(0, 0, "Parse Resume");
		PippenSaveResumeHeader* ResumeHeader = nullptr;

		// Validate the resume data.
		if (InOptions->ResumeDataSize < sizeof(PippenSaveResumeHeader))
		{
			REPORT_CONTEXT("Resume data too small");
			Result = PippenApplyCreateResult_InvalidResumeData;
		}

		ResumeHeader = (PippenSaveResumeHeader*)InOptions->ResumeData;
		if (Result == PippenApplyCreateResult_Success &&
			ResumeHeader->Magic != 'PIPR')
		{
			REPORT_CONTEXT("Resume data magic mismatch");
			Result = PippenApplyCreateResult_InvalidResumeData;
		}

		// Does this resume apply to us?
		if (Result == PippenApplyCreateResult_Success &&
			memcmp(ResumeHeader->MetadataGcmAuthTag, Context->PatchHeader.GcmAuthTag, sizeof(ResumeHeader->MetadataGcmAuthTag)) != 0)
		{
			REPORT_CONTEXT("Resume data auth mismatch");
			Result = PippenApplyCreateResult_InvalidResumeData;
		}

		if (Result == PippenApplyCreateResult_Success &&
			ResumeHeader->SizeIncludingHeader != InOptions->ResumeDataSize)
		{
			REPORT_CONTEXT("Resume data size mismatch");
			Result = PippenApplyCreateResult_InvalidResumeData;
		}

		// Hash the payload for consistency
		if (Result == PippenApplyCreateResult_Success)
		{
			uint32_t CheckHash = (uint32_t)PippenApplyXxHashBuffer((uint8_t*)(ResumeHeader + 1), ResumeHeader->SizeIncludingHeader - sizeof(PippenSaveResumeHeader));
			if (CheckHash != ResumeHeader->XxHash)
			{
				REPORT_CONTEXT("Resume data hash mismatch");
				Result = PippenApplyCreateResult_InvalidResumeData;
			}
		}

		// Sanity check the count.
		if (Result == PippenApplyCreateResult_Success)
		{
			if (sizeof(PippenSaveResumeBOLEntry) * ResumeHeader->Count + sizeof(PippenSaveResumeHeader) > ResumeHeader->SizeIncludingHeader)
			{
				// The count is wrong, we could crash on read.
				REPORT_CONTEXT("Resume data count corruption");
				Result = PippenApplyCreateResult_InvalidResumeData;
			}
		}

		// We know we can read the entries, get the total data size. This is hashed so should be safe barring bad actor.
		PippenSaveResumeBOLEntry* BOL = nullptr;
		uint64_t DataSize = 0;
		if (Result == PippenApplyCreateResult_Success)
		{
			BOL = (PippenSaveResumeBOLEntry*)(ResumeHeader + 1);
			for (uint64_t i = 0; i < ResumeHeader->Count; i++)
			{
				DataSize += BOL[i].Size;
			}

			if (sizeof(PippenSaveResumeBOLEntry) * ResumeHeader->Count + sizeof(PippenSaveResumeHeader) + DataSize != ResumeHeader->SizeIncludingHeader)
			{
				REPORT_CONTEXT("Resume data size corruption");
				Result = PippenApplyCreateResult_InvalidResumeData;
			}
		}

		if (Result == PippenApplyCreateResult_Success)
		{
			uint8_t* DataRead = (uint8_t*)(BOL + ResumeHeader->Count);
			for (uint64_t i = 0; i < ResumeHeader->Count; i++)
			{
				ExportCacheEntry* Export = Context->ExportsCache.Add(
					((uint64_t)BOL[i].FileOffsetHigh << 32) | ((uint64_t)BOL[i].FileOffsetLow),
					BOL[i].FromFile,
					BOL[i].Size);

				Export->RefCount = BOL[i].RefCount;
				Export->WasImported = 1;
				Export->Buffer = malloc(BOL[i].Size);
				memcpy(Export->Buffer, DataRead, BOL[i].Size);

				DataRead += BOL[i].Size;
			}

			Context->ExportsCacheBytes = DataSize;
			Context->PeakExportsCacheBytes = Context->ExportsCacheBytes;
		}
	}

	if (Result == PippenApplyCreateResult_Success)
	{
		Context->ThreadPackReferenceTaken = true;
		if (Context->Options.ThreadPack)
		{
			((PippenThreadPack*)Context->Options.ThreadPack)->AddRef();
		}
		else
		{
			Context->Options.ThreadPack = PippenThreadPackCreate(Context->Options.ThreadOptions);
			if (!Context->Options.ThreadPack)
			{
				Result = PippenApplyCreateResult_ThreadCreateFailed;
			}
		}

		if (Result == PippenApplyCreateResult_Success)
		{
			Context->DidAddToThreadPack = true;
			PippenThreadPackRegisterContext(Context);
		}
	}

	if (Result != PippenApplyCreateResult_Success)
	{
		Context->Destroy();
		free(Context);
		Context = nullptr;
	}

	*OutContext = Context;
	return Result;
}

void PippenApplyDestroy(HPIPPENAPPLY Handle)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return;
	}
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context)
	{
		return;
	}

	uint32_t OutstandingJobs = Context->OutstandingJobCount.Load();
	if (OutstandingJobs)
	{
		// The jobs may have finished by the time we get here, but we also know
		// that in the time since we captured the variable we are going to get 
		// OutstandingJobs number of semaphore releases. So we can wait on that
		// many and expect to get them. Once we have them all, then we also know
		// that the job threads are no longer touching the context and we can destroy
		// them.

		// If we're destroying with jobs out, it's because something has gone wrong
		// and we may be paused - unpause to make sure the job thread will process the
		// jobs
		PippenApplyAbort(Context);

		while (OutstandingJobs > 0)
		{
			if (Context->ReadDoneSemaphore.Acquire(5000))
			{
				OutstandingJobs--;
			}
		}

		// Nothing else should have created any jobs since we require that
		// PippenApplyDestroy is never called when PippenApplyRun is.
	}

	Context->Destroy();
	free(Context);
}

static PippenApplyRunResult FinishAbort_MainThread(PippenApplyContext& Context)
{
	while (Context.OutstandingJobCount.Load() > 0)
	{
		// As jobs complete they'll still bump this semaphore.
		Context.ReadDoneSemaphore.Acquire(5000);
	}
	Context.Error = PippenApplyRunResult_Aborted;
	return PippenApplyRunResult_Aborted;
}

PippenApplyRunResult PippenApplyRun(HPIPPENAPPLY Handle)
{
	tmFunction(0, 0);
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return PippenApplyRunResult_Failed_Parameters;
	}
	PippenApplyContext* ContextPtr = (PippenApplyContext*)Handle;
	if (!ContextPtr)
	{
		return PippenApplyRunResult_Failed_Parameters;
	}

	PippenApplyContext& Context = *ContextPtr;

	// If we're resuming we have a stale out of disk space error.
	if (Context.Error == PippenApplyRunResult_OutOfDiskSpace)
	{
		Context.Error = PippenApplyRunResult_Success;
		Context.WriteThreadDiskSpaceLatch = false;
	}

	uint64_t StartCycles = HAL.FastWallClockFn();

	for (; Context.CurrentFileIndex < Context.PatchMeta->NumFiles; Context.CurrentFileIndex++)
	{
		tmZone(0, 0, "File %d", Context.CurrentFileIndex);

		if (Context.Abort.Load())
		{
			return FinishAbort_MainThread(Context);
		}

		bool DeletingFile = ((uint8_t)Context.PatchFiles[Context.CurrentFileIndex].Flags & (uint8_t)EPatchInPlaceFileFlags::Deleting) != 0;

		uint64_t CurrentFileSize;
		PippenFileHandle CurrentFileHandle;
		{
			// A file we are deleting is only opened to harvest its exports, so it must already exist
			// and is never created. If it is gone, a previous run already finished it: its exports
			// (if any) arrived with the resume data, and anything still missing falls back to a
			// backup read. There is nothing left to do, so skip it.
			bool FileMissing = false;
			OpenPatchFile* PatchFile = GetPatchFile_MainThread(ContextPtr, Context.CurrentFileIndex, DeletingFile, &FileMissing);
			if (!PatchFile && DeletingFile)
			{
				const char* FileName = Context.StringTableBase + Context.PatchFiles[Context.CurrentFileIndex].FileNameStringTableIndex;
				if (FileMissing)
				{
					REPORT_CONTEXT_REF("Skipping already deleted file: %s/%s", Context.InstallDirectory, FileName);

					const uint32_t SectionCount = Context.PatchFiles[Context.CurrentFileIndex].SectionCount;
					for (uint32_t SectionIndex = 0; SectionIndex < SectionCount; SectionIndex++)
					{
						Context.FileSectionsContexts[Context.FileBaseSectionIndex + SectionIndex].State = ESectionState::Complete;
					}
					Context.FileBaseSectionIndex += SectionCount;
					Context.FileCompletedSectionCount = 0;
					continue;
				}

				REPORT_CONTEXT_REF("Failed to open install file for deletion: %s/%s", Context.InstallDirectory, FileName);
			}
			if (!PatchFile)
			{
				// Failed to open the file, we're boned. Since we only have one file in flight,
				// we know we have nothing that needs to get cleaned up and we can break.
				Context.Error = PippenApplyRunResult_Failed_Open;
				break;
			}

			// Can't hold on to the PatchFile pointer as the underlying array might get reallocd.
			CurrentFileHandle = PatchFile->Handle;
			CurrentFileSize = PatchFile->CachedFileSize;
		}

		REPORT_CONTEXT_REF("Starting file: %s/%s sections: %d", 
			Context.InstallDirectory, 
			Context.StringTableBase + Context.PatchFiles[Context.CurrentFileIndex].FileNameStringTableIndex, 
			Context.PatchFiles[Context.CurrentFileIndex].SectionCount);

		bool SectionFailed = false;
		for (;;)
		{
			if (Context.FileCompletedSectionCount == Context.PatchFiles[Context.CurrentFileIndex].SectionCount)
			{
				// File is complete
				break;
			}

			if (Context.Abort.Load())
			{
				return FinishAbort_MainThread(Context);
			}

			// Check for any payload chunk completions. We do this every tick to avoid annoying race conditions
			// where in error scenarios we have to decrement the imports remaining on payloads that are still reading
			// and could end up completing before their reads do and don't have an owner to release them.
			for (uint32_t i = 0; i < WorkingPayloadChunkCount; i++)
			{
				uint32_t ChunkIndex = Context.PayloadChunkBufferOwners[i];
				if (ChunkIndex != ~0U)
				{
					if (Context.PayloadChunkStates[ChunkIndex].PendingDelete)
					{
						uint8_t State = Context.PayloadChunkStates[ChunkIndex].ChunkState.Load();
						
						// If it's still reading, we don't own the state and have to wait.
						if (State == EPayloadChunkState::Reading)
						{
							continue;
						}

						REPORT_CONTEXT_REF("Releasing chunk %d", ChunkIndex);

						Context.WorkingPayloadChunkOutstanding--;
						free(Context.PayloadChunkBuffers[i]);
						Context.PayloadChunkBuffers[i] = nullptr;
						Context.PayloadChunkStates[ChunkIndex].ChunkState.Store(EPayloadChunkState::Released);
						Context.PayloadChunkBufferOwners[i] = ~0U;
					}
				}
			}

			// Check if we have space to start another patch chunk read/decompress.
			{
				for (;;)
				{
					if (Context.WorkingPayloadChunkOutstanding == WorkingPayloadChunkCount)
					{
						// async slots are filled.
						break;
					}

					if (Context.NextPayloadChunkPreloadIndex < Context.PatchMeta->PatchDataChunkCount)
					{
						GetPayloadChunk_MainThread(&Context, Context.NextPayloadChunkPreloadIndex);
						Context.NextPayloadChunkPreloadIndex--;
					}
					else
					{
						break;
					}
				}
			}

			// Try and advance as far as we can before we have to wait on dependencies.
			uint32_t WaitingSectionCount = 0;

			bool SectionAdvanced = false;

			uint32_t WorkingSection = Context.FileCompletedSectionCount;
			for ( ; WorkingSection < Context.PatchFiles[Context.CurrentFileIndex].SectionCount; )
			{
				FileSectionContext& SectionContext = Context.FileSectionsContexts[WorkingSection + Context.FileBaseSectionIndex];

				if (SectionContext.State == ESectionState::Complete)
				{
					// Done with this section, move to the next. If we were the oldest working section then
					// we are no longer working and are retired.
					if (Context.FileCompletedSectionCount == WorkingSection)
					{
						Context.FileCompletedSectionCount++;
					}
					WorkingSection++;
					continue;
				}

				// Here we still need work. We don't want to get too far ahead and queue too much stuff, so we allow
				// two sections to not progress. Since we know we can evaluate in order, we know there's no way we waiting
				// on something later.
				ESectionState OldState = SectionContext.State;
				ProcessFileSection_MainThread(Context, Context.FileSectionsContexts, WorkingSection + Context.FileBaseSectionIndex, CurrentFileHandle, CurrentFileSize);
				if (SectionContext.State == ESectionState::Complete)
				{
					// Release the write buffer for another to use.
					ReleaseSectionBuffer(&Context, SectionContext.WriteBuffer);
					SectionContext.WriteBuffer = nullptr;
					ReleaseSectionBuffer(&Context, SectionContext.StateBuffer);
					SectionContext.StateBuffer = nullptr;
				}

				if (SectionContext.State == ESectionState::Failed)
				{
					// We cannot complete the patch _at all_ and just fail.
					SectionFailed = true;

					// If the failure is because of disk space then we clear the failure and return to the caller
					// for them to try and resume. We leave the failure on the context so that SaveResumeData can reference it.
					if (Context.Error == PippenApplyRunResult_OutOfDiskSpace)
					{
						// Set the state to kick the write again for the next call.
						SectionContext.State = ESectionState::Write;

						// And return to the caller to handle the out of disk space error.
						return PippenApplyRunResult_OutOfDiskSpace;
					}
					break;
				}
				
				// If the state didn't advance, then it's waiting on something which must be an async job
				// that will post to ReadDonePost, otherwise we will deadlock.
				if (SectionContext.State == OldState)
				{
					WaitingSectionCount++;
					if (WaitingSectionCount == Context.Options.MaxOutstandingSections || // \todo make this a config option to control how wide we go.
						(WorkingSection + 1 == Context.PatchFiles[Context.CurrentFileIndex].SectionCount))
					{
						tmZone(0, TMZF_IDLE, "Waiting");

						// We should never actually time out here as things should happen fast, but this is to prevent
						// weird deadlock scenarios (and to facilitate debugging them)
						Context.ReadDoneSemaphore.Acquire(5000);

						// Then re-evaluate all our working sections since we don't know which section
						// completed its work.
						break;
					}

					// if we have a section that advanced and now we're waiting, go back and recheck
					// all our in-flight sections so that we don't race ahead and spend a bunch of
					// time starting a bunch of sections when an older one could have completed work.
					// \todo not sure if this is needed since we cap our started section count - without it
					// we'll cap out at our max waiting count and then wait.
					if (SectionAdvanced)
					{
						break;
					}

					// Otherwise, try and start another section.
					WorkingSection++;
					continue;
				}

				// If we got here, then the section advanced and we should retry it by falling through the
				// loop.
				SectionAdvanced = true;
				break;
			}

			if (SectionFailed)
			{
				break;
			}
		} // end while we are pumping sections.

		if (SectionFailed)
		{
			break;
		}

		Context.FileBaseSectionIndex += Context.PatchFiles[Context.CurrentFileIndex].SectionCount;
		Context.FileCompletedSectionCount = 0;
			
		// Set the eof. A file we are about to delete was opened read-only and needs no truncate.
		if (!DeletingFile &&
			!HAL.FileTruncateFn(Context.Options.FileContextPtr, CurrentFileHandle, Context.PatchFiles[Context.CurrentFileIndex].NewFileSize))
		{
			// this is probably an application error - but we don't really have a way to fix it other than "try again".
			// \todo what to do here?
		}

		// We no longer need the file by definition.
		HAL.FileCloseFn(Context.Options.FileContextPtr, CurrentFileHandle);

		RemovePatchFile_MainThread(ContextPtr, Context.CurrentFileIndex);

		// We delete after we're done harvesting any exports.
		if (DeletingFile)
		{
			char* PatchFileName = AllocatePatchFileName(Context.InstallDirectory, Context.StringTableBase + Context.PatchFiles[Context.CurrentFileIndex].FileNameStringTableIndex);

			if (!HAL.FileDeleteFn(Context.Options.FileContextPtr, PatchFileName))
			{
				REPORT_CONTEXT_REF("Failed to delete %s", PatchFileName);
			}
			free(PatchFileName);
		}

	} // end for each file.

	uint64_t EndCycles = HAL.FastWallClockFn();

	double TotalMs = HAL.ToMsFn(EndCycles - StartCycles);
	
	REPORT_CONTEXT_REF("Total Time: %'.0f ms", TotalMs);

	uint64_t TotalReadBytes = Context.TotalStateReadBytes.Load() + Context.TotalPayloadReadBytes.Load() + Context.TotalReadAheadBytes.Load();
	double TotalReadMs = HAL.ToMsFn(Context.TotalReadCycles.Load());
	REPORT_CONTEXT_REF("    Total Read Time: %'.0f ms", TotalReadMs);
	REPORT_CONTEXT_REF("    Total Read Rate: %.3f gb/s", .000001f * TotalReadBytes / TotalReadMs);

	REPORT_CONTEXT_REF("    State Read Bytes: %'llu", Context.TotalStateReadBytes.Load());
	REPORT_CONTEXT_REF("    Payload Read Bytes: %'llu", Context.TotalPayloadReadBytes.Load());
	REPORT_CONTEXT_REF("    Read Ahead Bytes: %'llu", Context.TotalReadAheadBytes.Load());

	double TotalWriteMs = HAL.ToMsFn(Context.TotalWriteCycles.Load());	
	REPORT_CONTEXT_REF("    Write Time: %'.0f ms", TotalWriteMs);
	REPORT_CONTEXT_REF("    Write Bytes: %'llu", Context.TotalWriteBytes.Load());
	REPORT_CONTEXT_REF("    Write Rate: %.3f gb/s", .000001f * Context.TotalWriteBytes.Load() / TotalWriteMs);

	double TotalDecompMs = HAL.ToMsFn(Context.TotalDecompressCycles.Load());
	REPORT_CONTEXT_REF("    Decomp Time: %'.0f ms", TotalDecompMs);
	REPORT_CONTEXT_REF("    Decomp Bytes: %'llu", Context.TotalDecompressBytes.Load());
	REPORT_CONTEXT_REF("    Decomp Rate: %.3f gb/s", .000001f * Context.TotalDecompressBytes.Load() / TotalDecompMs);

	double TotalDecryptMs = HAL.ToMsFn(Context.DecryptCycles.Load());
	REPORT_CONTEXT_REF("    Decrypt Time: %'.0f ms", TotalDecryptMs);
	REPORT_CONTEXT_REF("    Decrypt Bytes: %'llu", Context.DecryptedBytes.Load());
	REPORT_CONTEXT_REF("    Decrypt Rate: %.3f gb/s", .000001f * Context.DecryptedBytes.Load() / TotalDecryptMs);

	REPORT_CONTEXT_REF("    Read Section Count: %'u / %'u", Context.ReadSectionCount, Context.PatchTotalSections);
	REPORT_CONTEXT_REF("    Write Section Count: %'u / %'u", Context.WriteSectionCount, Context.PatchTotalSections);

	REPORT_CONTEXT_REF("    Peak Exports Size: %'llu bytes", Context.PeakExportsCacheBytes);
	REPORT_CONTEXT_REF("    Exports Time: %.0f ms", HAL.ToMsFn(Context.TotalExportsCycles));
	REPORT_CONTEXT_REF("    Peak Open Patch Files: %d", Context.PeakOpenFiles);
	
	REPORT_CONTEXT_REF("Done: Error=%d", (int32_t)Context.Error);

	return Context.Error;
}

void PippenApplyDeleteResumeData(uint8_t* ResumeData)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return;
	}
	if (ResumeData)
	{
		free(ResumeData);
	}
}

bool PippenApplySaveResumeData(HPIPPENAPPLY Handle, uint8_t** OutResumeData, uint64_t* OutResumeDataSize)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return false;
	}
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context ||
		!OutResumeData ||
		!OutResumeDataSize ||
		Context->Error != PippenApplyRunResult_OutOfDiskSpace)
	{
		// We can only save resume data right now if we've run out of disk space and have paused
		// execution as a result, or if it's a user pause.
		return false;
	}

	// Serialize out any data we have loaded from disk that isn't available anymore so that
	// we can destroy and recreate the pippen context entirely and continue the patch application
	// without any lost data.
	uint64_t BytesForBOL = sizeof(PippenSaveResumeBOLEntry) * Context->ExportsCache.Size();

	uint64_t BytesForData = 0;
	for (ExportCacheEntry* Entry = Context->ExportsCache.First(); Entry; Entry = Context->ExportsCache.Next(Entry))
	{
		BytesForData += Entry->Size;
	}

	uint64_t SizeIncludingHeader = BytesForData + BytesForBOL + sizeof(PippenSaveResumeHeader);

	uint8_t* ResumeData = MallocZArray<uint8_t>(SizeIncludingHeader);
	PippenSaveResumeHeader* Header = (PippenSaveResumeHeader*)ResumeData;
	Header->Magic = 'PIPR';
	Header->Count = Context->ExportsCache.Size();
	Header->SizeIncludingHeader = SizeIncludingHeader;
	memcpy(Header->MetadataGcmAuthTag, Context->PatchHeader.GcmAuthTag, sizeof(Header->MetadataGcmAuthTag));

	PippenSaveResumeBOLEntry* BOL = (PippenSaveResumeBOLEntry*)(Header+1);

	uint8_t* DataBase = (uint8_t*)(BOL+Context->ExportsCache.Size());

	uint64_t Index = 0;
	for (ExportCacheEntry* Entry = Context->ExportsCache.First(); Entry; Entry = Context->ExportsCache.Next(Entry), Index++)
	{
		BOL[Index].FileOffsetLow = (uint32_t)(Entry->FileOffset & 0xffffffffu);
		BOL[Index].FileOffsetHigh = (uint32_t)(Entry->FileOffset >> 32);
		BOL[Index].FromFile = Entry->FromFile;
		BOL[Index].Size = Entry->Size;
		BOL[Index].RefCount = Entry->RefCount;
		memcpy(DataBase, Entry->Buffer, BOL[Index].Size);
		DataBase += BOL[Index].Size;
	}

	uint64_t XxHash64 = PippenApplyXxHashBuffer(ResumeData + sizeof(PippenSaveResumeHeader), SizeIncludingHeader - sizeof(PippenSaveResumeHeader));
	Header->XxHash = (uint32_t)XxHash64;

	*OutResumeData = ResumeData;
	*OutResumeDataSize = SizeIncludingHeader;
	return true;
}

static void WakeThreadPackForWork(PippenThreadPack* ThreadPack)
{
	ThreadPack->ReadJobSemaphore.ReleaseCount(ThreadPack->Options.ReadThreads);
	ThreadPack->WriteJobSemaphore.Release();
	ThreadPack->ProcessJobSemaphore.ReleaseCount(ThreadPack->Options.ProcessThreads);
}

void PippenApplyAbort(HPIPPENAPPLY Handle)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return;
	}
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context)
	{
		return;
	}

	// If the context is paused, the worker threads won't pick up any of the 
	// jobs that need to drain before PippenApplyRun can return
	bool WasPaused = Context->Paused.Store(false);

	if (!Context->Abort.Store(true))
	{
		Context->ReadDoneSemaphore.Release();
	}

	if (WasPaused)
	{
		WakeThreadPackForWork((PippenThreadPack*)Context->Options.ThreadPack);
	}
}

void PippenApplySetPaused(HPIPPENAPPLY Handle, bool Paused)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return;
	}
	if (!Handle)
	{
		return;
	}

	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	PippenThreadPack* ThreadPack = (PippenThreadPack*)Context->Options.ThreadPack;

	bool WasPaused = Context->Paused.Store(Paused);
	if (WasPaused && !Paused)
	{
		// Resuming - wake up the threads for work.
		WakeThreadPackForWork(ThreadPack);
		Context->ReadDoneSemaphore.Release();
	}
}

float PippenApplyGetProgress(HPIPPENAPPLY Handle)
{
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context)
	{
		return 0;
	}
	
	uint64_t ProgressInt = Context->PatchProgress.Load();
	return ProgressInt / 2048.0f;
}

uint32_t PippenApplyGetFileCount(HPIPPENAPPLY Handle)
{
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context)
	{
		return 0;
	}
	return Context->PatchMeta->NumFiles;
}

const char* PippenApplyGetFileName(HPIPPENAPPLY Handle, uint32_t Index)
{
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context || Index >= Context->PatchMeta->NumFiles)
	{
		return 0;
	}
	return Context->StringTableBase + Context->PatchFiles[Index].FileNameStringTableIndex;
}


bool PippenApplyGetFileMetadata(HPIPPENAPPLY Handle, uint32_t Index, PippenFileMetadata* OutMetadata)
{
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context || Index >= Context->PatchMeta->NumFiles || !OutMetadata)
	{
		return false;
	}

	OutMetadata->Filename = Context->StringTableBase + Context->PatchFiles[Index].FileNameStringTableIndex;
	OutMetadata->OldFileSize = Context->PatchFiles[Index].OldFileSize;
	OutMetadata->NewFileSize = Context->PatchFiles[Index].NewFileSize;
	OutMetadata->WillBeDeleted = ((uint8_t)Context->PatchFiles[Index].Flags & (uint8_t)EPatchInPlaceFileFlags::Deleting) ? true : false;
	return true;
}

uint32_t PippenApplyGetPayloadFileCount(HPIPPENAPPLY Handle)
{
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context)
	{
		return 0;
	}
	return Context->PatchMeta->PayloadFileCount;
}

uint64_t PippenApplyGetPayloadFileSize(HPIPPENAPPLY Handle, uint32_t Index)
{
	PippenApplyContext* Context = (PippenApplyContext*)Handle;
	if (!Context || Index >= Context->PatchMeta->PayloadFileCount)
	{
		return 0;
	}

	return Context->PayloadFiles[Index].InitialFileSize;
}

void PippenGetDefaultSaveDescriptorParameters(PippenSaveDescriptorParameters* OutOptions)
{
	if (OutOptions)
	{
		memset(OutOptions, 0, sizeof(PippenSaveDescriptorParameters));
	}
}

bool PippenSavePatchDescriptors(const char* InPatchFilename, const PippenSaveDescriptorParameters* InOptions, const char* InOutputDirectory)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return false;
	}
	if (InOutputDirectory == nullptr ||
		InPatchFilename == nullptr ||
		InOptions == nullptr )
	{
		return false;
	}

	PippenApplyCreateParameters CreateOptions;
	PippenGetDefaultApplyCreateParameters(&CreateOptions);
	CreateOptions.FileContextPtr = InOptions->FileContextPtr;
	CreateOptions.LogContextPtr = InOptions->LogContextPtr;
	memcpy(CreateOptions.EncryptionKey, InOptions->EncryptionKey, sizeof(CreateOptions.EncryptionKey));

	PippenApplyContext* Context;
	PippenApplyCreateResult ContextParseResult = PippenOpenContext(InPatchFilename, CreateOptions, &Context);
	if (ContextParseResult != PippenApplyCreateResult_Success)
	{
		return false;
	}

	bool Succeeded = true;

	uint32_t FileBaseSectionIndex = 0;
	for (uint32_t FileIndex = 0; FileIndex < Context->PatchMeta->NumFiles; FileBaseSectionIndex += Context->PatchFiles[FileIndex].SectionCount, FileIndex++)
	{
		if ((uint8_t)Context->PatchFiles[FileIndex].Flags & (uint8_t)EPatchInPlaceFileFlags::Deleting)
		{
			continue;
		}

		char* PathAndFileName = nullptr;
		{
			int AllocateLen = stbapply_snprintf(0, 0, "%s/%s.patch", InOutputDirectory, Context->StringTableBase + Context->PatchFiles[FileIndex].FileNameStringTableIndex);
			PathAndFileName = (char*)malloc(AllocateLen + 1);
			stbapply_snprintf(PathAndFileName, AllocateLen + 1, "%s/%s.patch", InOutputDirectory, Context->StringTableBase + Context->PatchFiles[FileIndex].FileNameStringTableIndex);
		}

		struct PDImport
		{
			uint64_t FileOffset;
			uint64_t Size;
			char Designator;
			uint8_t RunByte;
		};

		size_t TotalImportCount = 0;
		for (uint32_t SectionIndex = 0 ; SectionIndex < Context->PatchFiles[FileIndex].SectionCount; SectionIndex++)
		{
			FileSectionContext& SectionContext = Context->FileSectionsContexts[FileBaseSectionIndex + SectionIndex];
			TotalImportCount += SectionContext.ImportCount;
		}

		PDImport* Imports = (PDImport*)malloc(sizeof(PDImport) * TotalImportCount);
		memset(Imports, 0, sizeof(PDImport) * TotalImportCount);
		TotalImportCount = 0;

		uint64_t CurrentFileOffset = 0;
		for (uint32_t SectionIndex = 0 ; SectionIndex < Context->PatchFiles[FileIndex].SectionCount; SectionIndex++)
		{
			FileSectionContext& SectionContext = Context->FileSectionsContexts[FileBaseSectionIndex + SectionIndex];

			for (uint32_t ImportIndex = 0; ImportIndex < SectionContext.ImportCount; ImportIndex++)
			{
				ImportStreamState State;
				ReadImportStream(&SectionContext.ImportTypeReader, &SectionContext.ImportStream, &State);

				PDImport& I = Imports[TotalImportCount];
				TotalImportCount++;

				I.Size = State.ImportSize;
				I.FileOffset = CurrentFileOffset;

				switch (State.ImportType)
				{
				case EMatchSource::Memset:
				{
					I.Designator = 'R'; // Run of bytes
					I.RunByte = State.MemsetValue;
					break;
				}
				case EMatchSource::LZ:
				{
					// not supported yet...
					Succeeded = false;
					break;
				}
				case EMatchSource::InstalledData:
				{
					I.Designator = 'M'; // match
					break;
				}
				case EMatchSource::NewData:
				{
					I.Designator = 'N'; // no-match
					break;
				}
				}

				CurrentFileOffset += State.ImportSize;
			}
		}

		// Collapse any imports that are split due to section.
		if (TotalImportCount > 1)
		{
			for (size_t i = 0; i < TotalImportCount-1; i++)
			{
				if (Imports[i].Designator == Imports[i+1].Designator)
				{
					if (Imports[i].Designator == 'R' && Imports[i].RunByte != Imports[i+1].RunByte)
					{
						continue; // can't collapse runs of different byts.
					}
					Imports[i].Size += Imports[i+1].Size;

					size_t CountToMove = TotalImportCount - (i + 2);
					memmove(Imports + i + 1, Imports + i + 2, CountToMove * sizeof(PDImport));

					i--;
					TotalImportCount--;
					continue;
				}
			}
		}

		PippenFileHandle File = nullptr;
		
		if (Succeeded)
		{
			File = HAL.FileOpenFn(InOptions->FileContextPtr, PathAndFileName, PippenFileCreateAlways, false, true, nullptr);
			if (!File)
			{
				REPORT_CONTEXT("Unable to open output file %s", PathAndFileName);
				Succeeded = false;
			}
		}

		free(PathAndFileName);

		// Each line for our output is short - it's just a match type, offset, size.
		uint32_t OutputBufferLimit = 16 << 20;
		char* OutputBuffer = (char*)malloc(OutputBufferLimit);
		uint32_t OutputBufferLevel = 0;
		
		uint64_t Current = 0;
		if (Succeeded)
		{
			for (size_t ImportIndex = 0; ImportIndex < TotalImportCount; ImportIndex++)
			{
				PDImport& Import = Imports[ImportIndex];

				char* OutputLine = OutputBuffer + OutputBufferLevel;
				if (OutputBufferLevel + 255 > OutputBufferLimit)
				{
					// Flush
					if (HAL.FileWriteAtFn(InOptions->FileContextPtr, File, (uint8_t*)OutputBuffer, OutputBufferLevel, Current) != PippenFileWriteSuccess)
					{
						Succeeded = false;
						break;
					}
					Current += OutputBufferLevel;
					OutputBufferLevel = 0;
					OutputLine = OutputBuffer;
				}

				OutputLine[0] = Import.Designator;
				OutputLine[1] = ',';
				int Position = 2;
				int Ret = stbapply_snprintf(OutputLine + Position, 256-Position, "%llu", Import.FileOffset);
				Position += Ret;
				if (Ret == -1 || Position >= 255)
				{
					Succeeded = false;
					break;
				}
				OutputLine[Position] = ',';
				Position++;
				Ret = stbapply_snprintf(OutputLine + Position, 256-Position, "%llu", Import.Size);
				Position += Ret;
				if (Ret == -1 || Position >= 255)
				{
					Succeeded = false;
					break;
				}
				if (Import.Designator == 'R')
				{
					OutputLine[Position] = ',';
					Position++;
					Ret = stbapply_snprintf(OutputLine + Position, 256-Position, "%u", Import.RunByte);
					Position += Ret;
					if (Ret == -1 || Position >= 255)
					{
						Succeeded = false;
						break;
					}
				}

				OutputLine[Position] = '\n';
				Position++;

				OutputBufferLevel += Position;
			}
		}

		if (Succeeded && OutputBufferLevel)
		{
			if (HAL.FileWriteAtFn(InOptions->FileContextPtr, File, (uint8_t*)OutputBuffer, OutputBufferLevel, Current) != PippenFileWriteSuccess)
			{
				Succeeded = false;
			}	
		}

		free(Imports);
		free(OutputBuffer);

		if (File)
		{
			HAL.FileCloseFn(InOptions->FileContextPtr, File);
		}
	}

	Context->Destroy();
	free(Context);
	return Succeeded;

}

void PippenGetDefaultReEncryptParameters(PippenReEncryptParameters* OutOptions)
{
	if (OutOptions)
	{
		memset(OutOptions, 0, sizeof(PippenReEncryptParameters));
	}
}

bool PippenReEncrypt(const char* InPatchFilename, const PippenReEncryptParameters* InOptions)
{
	if (!PippenHALFunctionsAreValid(&HAL))
	{
		return false;
	}
	if (InPatchFilename == nullptr ||
		InOptions == nullptr)
	{
		return false;
	}

	PippenApplyCreateParameters CreateOptions;
	PippenGetDefaultApplyCreateParameters(&CreateOptions);
	CreateOptions.FileContextPtr = InOptions->FileContextPtr;
	CreateOptions.LogContextPtr = InOptions->LogContextPtr;
	if (InOptions->DecryptionKey != nullptr)
	{
		memcpy(CreateOptions.EncryptionKey, InOptions->DecryptionKey, sizeof(CreateOptions.EncryptionKey));
	}

	PippenApplyContext* Context;
	PippenApplyCreateResult ContextParseResult = PippenOpenContext(InPatchFilename, CreateOptions, &Context);
	if (ContextParseResult != PippenApplyCreateResult_Success)
	{
		return false;
	}

	// If we are decrypting and it's already decrypted don't bother.
	if (InOptions->EncryptionKey == nullptr &&
		!Context->Encrypted)
	{
		REPORT_CONTEXT("Patch was already cleartext");
		Context->Destroy();
		free(Context);
		return true;
	}

	bool Succeeded = true;
	// Iterate all the patch payload files and reencrypt all the chunks.
	for (uint32_t PayloadFileIndex = 0; 
		Succeeded && PayloadFileIndex < Context->PatchMeta->PayloadFileCount; 
		PayloadFileIndex++)
	{
		char* OpenFileName = AllocatePayloadFileName(Context->PayloadBaseFileName, PayloadFileIndex);
		REPORT_CONTEXT("Opening %s", OpenFileName);

		PippenFileHandle File = HAL.FileOpenFn(InOptions->FileContextPtr, OpenFileName, PippenFileOpenExisting, true, true, nullptr);
		if (!File)
		{
			REPORT_CONTEXT("Failed to open %s", OpenFileName);
			Succeeded = false;
			break;
		}

		uint32_t MaxCompressedSize = 0;
		for (uint32_t ChunkIndex = Context->PayloadFiles[PayloadFileIndex].StartChunkIndex;
			ChunkIndex < Context->PayloadFiles[PayloadFileIndex].EndChunkIndex;
			ChunkIndex++)
		{
			MaxCompressedSize = MaxInt32(MaxCompressedSize, Context->PayloadChunkMeta[ChunkIndex].CompressedSize);
		}

		uint8_t* DiskBuffer = (uint8_t*)malloc(MaxCompressedSize);
		uint8_t* EncryptedBuffer = (uint8_t*)malloc(MaxCompressedSize);

		uint64_t CurrentOffset = 0;
		for (uint32_t ChunkIndex = Context->PayloadFiles[PayloadFileIndex].StartChunkIndex;
			Succeeded && ChunkIndex < Context->PayloadFiles[PayloadFileIndex].EndChunkIndex;
			ChunkIndex++)
		{
			if (Succeeded && 
				!HAL.FileReadAtFn(InOptions->FileContextPtr, File, DiskBuffer, Context->PayloadChunkMeta[ChunkIndex].CompressedSize, CurrentOffset))
			{
				REPORT_CONTEXT("Failed to read chunk index %d at offset %llu in file %s", ChunkIndex, CurrentOffset, OpenFileName);
				Succeeded = false;
			}

			// This also handles unencrypted hash checks for consistency.
			if (Succeeded &&
				!DecryptOrHashCheckBuffer(
					InOptions->DecryptionKey,
					(uint32_t*)Context->PayloadChunkMeta[ChunkIndex].GcmIV, 
					(uint32_t*)Context->PayloadChunkMeta[ChunkIndex].GcmAuthTag,
					DiskBuffer,
					EncryptedBuffer,
					Context->PayloadChunkMeta[ChunkIndex].CompressedSize)
				)
			{
				REPORT_CONTEXT("Failed to decrypt chunk index %d at offset %llu in file %s", ChunkIndex, CurrentOffset, OpenFileName);
				Succeeded = false;
			}
			
			if (Succeeded &&
				!EncryptBuffer(InOptions->EncryptionKey,
					// Clearing const casts because we're specifically trying to edit the metadata
					(uint32_t*)Context->PayloadChunkMeta[ChunkIndex].GcmIV, 
					(uint32_t*)Context->PayloadChunkMeta[ChunkIndex].GcmAuthTag,
					EncryptedBuffer,
					DiskBuffer,
					Context->PayloadChunkMeta[ChunkIndex].CompressedSize)
				)
			{
				REPORT_CONTEXT("Failed to encrypt chunk index %d at offset %llu in file %s", ChunkIndex, CurrentOffset, OpenFileName);
				Succeeded = false;
			}

			if (Succeeded &&
				HAL.FileWriteAtFn(InOptions->FileContextPtr, File, DiskBuffer, Context->PayloadChunkMeta[ChunkIndex].CompressedSize, CurrentOffset) != PippenFileWriteSuccess)
			{
				REPORT_CONTEXT("Failed to write chunk index %d at offset %llu in file %s", ChunkIndex, CurrentOffset, OpenFileName);
				Succeeded = false;
			}

			CurrentOffset += Context->PayloadChunkMeta[ChunkIndex].CompressedSize;
		}

		free(OpenFileName);
		free(DiskBuffer);
		free(EncryptedBuffer);

		HAL.FileCloseFn(InOptions->FileContextPtr, File);
	}

	// The metadata has changed as we have new verification hashes and auth tags/IVs so we can't just
	// reencrypt it, we have to recompress it.
	void* CompressedMetadata = nullptr;
	int64_t CompressedLen = 0;
	if (Succeeded)
	{
		CompressedMetadata = malloc(OodleLZ_GetCompressedBufferSizeNeeded((OodleLZ_Compressor)InOptions->Compressor, Context->PatchHeader.UncompressedHeaderSize));
	
		CompressedLen = OodleLZ_Compress(
			(OodleLZ_Compressor)InOptions->Compressor,
			Context->PatchMetaBuffer, 
			Context->PatchHeader.UncompressedHeaderSize, 
			CompressedMetadata, 
			(OodleLZ_CompressionLevel)InOptions->Level);
		if (CompressedLen < 0 || CompressedLen > 0xffffffffu)
		{
			REPORT_CONTEXT("Failed to recompress metadata.");
			Succeeded = false;
		}
	}

	void* EncryptedMetadata = nullptr;

	PippenMetadataHeader Header = {};
	if (Succeeded)
	{
		Header.Magic = PIPH_MAGIC;
		Header.Version = CurrentMetadataVersion;
		Header.Flags = 0;
		if (InOptions->EncryptionKey != nullptr)
		{
			Header.Flags |= PippenMetadataFlag_Encrypted;
		}
		if (Context->RepairOnly)
		{
			Header.Flags |= PippenMetadataFlag_Repair;
		}
		Header.PayloadFileCount = (uint16_t)Context->PatchMeta->PayloadFileCount;
		Header.UncompressedHeaderSize = (uint32_t)Context->PatchHeader.UncompressedHeaderSize;
		Header.CompressedHeaderSize = (uint32_t)CompressedLen;

		EncryptedMetadata = malloc(CompressedLen);
		if (!EncryptBuffer(InOptions->EncryptionKey, 
			Header.GcmIV,
			Header.GcmAuthTag,
			(uint8_t*)CompressedMetadata,
			(uint8_t*)EncryptedMetadata,
			CompressedLen))
		{
			REPORT_CONTEXT("Failed to reencrypt metadata.");
			Succeeded = false;
		}
	}

	free(CompressedMetadata);
	CompressedMetadata = nullptr;

	PippenFileHandle MainPatchFile = nullptr;
	if (Succeeded)
	{
		MainPatchFile = HAL.FileOpenFn(InOptions->FileContextPtr, InPatchFilename, PippenFileCreateAlways, false, true, nullptr);
		if (!MainPatchFile)
		{
			REPORT_CONTEXT("Failed to open metadata file for write.");
			Succeeded = false;
		}
	}

	if (Succeeded && 
		HAL.FileWriteAtFn(InOptions->FileContextPtr, MainPatchFile, (uint8_t*)&Header, sizeof(Header), 0) != PippenFileWriteSuccess)
	{
		REPORT_CONTEXT("Failed to write metadata file header.");
		Succeeded = false;
	}

	if (Succeeded && 
		HAL.FileWriteAtFn(InOptions->FileContextPtr, MainPatchFile, EncryptedMetadata, CompressedLen, sizeof(Header)) != PippenFileWriteSuccess)
	{
		REPORT_CONTEXT("Failed to write metadata file contents.");
		Succeeded = false;
	}

	free(EncryptedMetadata);

	if (MainPatchFile)
	{
		HAL.FileCloseFn(InOptions->FileContextPtr, MainPatchFile);
	}

	Context->Destroy();
	free(Context);
	return Succeeded;
}

