// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <stdint.h>
#include <string.h>
#include <stdbool.h>

// This is the version that this header is for. Compare at runtime against
// PippenApplyGetVersion()/PippenGenerateGetVersion() to ensure correct lib/header linkage.
#define PIPPEN_HEADER_LIB_VERSION 5

typedef void* PippenFileHandle;

#ifdef __cplusplus
extern "C" {
#endif

typedef enum PippenFileCreateBehavior
{
	PippenFileOpenExisting,
	PippenFileOpenAlways,
	PippenFileCreateAlways
} PippenFileCreateBehavior;

typedef enum PippenFileWriteResult
{
	PippenFileWriteSuccess,
	PippenFileWriteOutOfDiskSpace,
	PippenFileWriteDeviceRemoved, // needed..?
	PippenFileWriteOtherFailure
} PippenFileWriteResult;

// These directly mirror the oodle compressor defines. See Oodle documentation for details,
// but generally you should use Kraken. The choice of compressor trades off decoding speed
// for compression level. Selkie is fastest with least compression, Leviathan is slowest with most
// compression.
typedef enum PippenCompressors
{
    PippenCompressorKraken = 8,
    PippenCompressorLeviathan = 13,
    PippenCompressorMermaid = 9,
    PippenCompressorSelkie = 11
} PippenCompressors;

// Opens a file on disk with the given create behavior and read/write access. Returns 0 if the open fails for any reason.
// OutFileMissing may be null. When provided it must be set on every call: true if the open failed because the file (or
// its directory) does not exist, false otherwise.
typedef PippenFileHandle (PippenFileOpenFn)(void* FileContextPtr, const char* Utf8FileName, PippenFileCreateBehavior CreateBehavior, bool NeedsReadAccess, bool NeedsWriteAccess, bool* OutFileMissing);

// Returns false if file still exists upon return. Meaning - if the file was already deleted,
// don't return false.
typedef bool (PippenFileDeleteFn)(void* FileContextPtr, const char* Utf8FileName);

typedef void (PippenFileCloseFn)(void* FileContextPtr, PippenFileHandle Handle);
typedef size_t (PippenFileSizeFn)(void* FileContextPtr, PippenFileHandle Handle);

// Read BufferSize bytes at FileOffset into Buffer, returning false unless all bytes were read successfully.
typedef bool (PippenFileReadAtFn)(void* FileContextPtr, PippenFileHandle Handle, void* Buffer, size_t BufferSize, size_t FileOffset);

// Write BufferSize bytes at FileOffset from Buffer, returning the write success.
typedef PippenFileWriteResult (PippenFileWriteAtFn)(void* FileContextPtr, PippenFileHandle Handle, const void* Buffer, size_t BufferSize, size_t FileOffset);

// Set the length of the file to the given size.
typedef bool (PippenFileTruncateFn)(void* FileContextPtr, PippenFileHandle Handle, size_t FileSize);


typedef struct PippenFileAbstractions
{
	PippenFileOpenFn* Open;
	PippenFileDeleteFn* Delete;
	PippenFileCloseFn* Close;
	PippenFileSizeFn* Size;
	PippenFileReadAtFn* ReadAt;
	PippenFileWriteAtFn* WriteAt;
	PippenFileTruncateFn* Truncate;
} PippenFileAbstractions;

typedef void (PippenLogFn)(const char* LogString, void* ContextPtr);

// Returns true for a wakeup, false if a timeout
typedef bool PippenWaitOnAddressFn(volatile void* Address, uint32_t CompareValue, uint32_t Milliseconds);

// Wakes a single thread waiting or all threads if AllWaiters is true.
typedef void PippenWakeByAddressFn(void* Address, bool AllWaiters);

typedef void (PippenThreadRunFn)(void* ThreadParameter);

// Creates a new thread that runs the given function, returning the handle that will be passed to JoinThread.
typedef void* (PippenCreateThreadFn)(void* UserPtr, PippenThreadRunFn* RunFn, void* ThreadParameter);

// Waits until the given thread handle has completed.
typedef void (PippenJoinThreadFn)(void* UserPtr, void* ThreadHandle);

// Returns a fast, monotonically increasing wall-clock tick.
typedef uint64_t (PippenFastWallClockFn)(void);

// Converts the cycles result to a human readable time in milliseconds.
typedef double (PippenToMillisecondsFn)(uint64_t Cycles);

// Returns Size bytes aligned to at least 16 bytes, or null on failure.
typedef void* (PippenAllocFn)(void* AllocUserPtr, size_t Size);
typedef void (PippenFreeFn)(void* AllocUserPtr, void* Memory);


typedef struct PippenHALFunctions
{
	// Synchronization
	PippenWaitOnAddressFn* WaitOnAddressFn; 
	PippenWakeByAddressFn* WakeByAddressFn;

	// Threading
	PippenCreateThreadFn* CreateThreadFn;
	PippenJoinThreadFn* JoinThreadFn;

	// Timing
	PippenFastWallClockFn* FastWallClockFn;
	PippenToMillisecondsFn* ToMsFn;

	// Logging
	PippenLogFn* LogFn; // Optional

	// File
	PippenFileOpenFn* FileOpenFn;
	PippenFileDeleteFn* FileDeleteFn;
	PippenFileCloseFn* FileCloseFn;
	PippenFileSizeFn* FileSizeFn;
	PippenFileReadAtFn* FileReadAtFn;
	PippenFileWriteAtFn* FileWriteAtFn;
	PippenFileTruncateFn* FileTruncateFn;

	// Memory. Optional as a pair: supply both or neither. When absent the library uses malloc/free.
	PippenAllocFn* AllocFn;
	PippenFreeFn* FreeFn;
	void* AllocUserPtr;
} PippenHALFunctions;

#ifdef __cplusplus
} // extern "C"
#endif
