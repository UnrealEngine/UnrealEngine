// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Coverage.h"

#include <cstddef>
#include <cstdint>

#if AUTORTFM_COVERAGE

// Everything the coverage exporter needs from the operating system and the
// object format, so that Coverage.cpp itself carries no platform conditionals.
// One implementation exists per platform, under a directory UnrealBuildTool
// includes only for that platform.
//
// Nothing here holds state of its own. Every image gets its own coverage file,
// so the files and mappings are values the caller keeps rather than globals.
namespace AutoRTFM::Coverage
{

// How long a name the platform reports may be, which bounds both an executable
// name and an image name.
constexpr size_t NameCapacity = 256;

// What the exporter needs to know about one loaded image.
struct FImageInfo final
{
	// The image's file name, without directory or extension. This is what names
	// the image's coverage file, and what the header records so that a coverage
	// file says which module it describes.
	char Name[NameCapacity] = {};

	// Whether this is the process's executable rather than a shared library it
	// loaded. A monolithic build has only this one.
	bool bIsMainImage = false;

	// The linker's build identifier for this image, from .note.gnu.build-id on
	// ELF or the PDB GUID and age on PE. Zero bytes when the image carries none.
	uint32_t BuildIdSize = 0;
	uint8_t BuildId[32] = {};
};

// Describes the loaded image that contains Address, returning false when the
// platform cannot say which image that is.
AUTORTFM_DISABLE bool GetImageInfo(const void* Address, FImageInfo& Out);

// The granularity a file mapping can be placed at, which is also the alignment
// the bitmap needs within the coverage file.
AUTORTFM_DISABLE uint64_t GetPageSize();

// Copies this process's executable name, without directory or extension, into
// Out, returning false when the platform cannot say what it is.
AUTORTFM_DISABLE bool GetExecutableName(char* Out, size_t Capacity);

// This process's identifier, which a path can ask for by name to keep several
// instances of one program apart while they are all running.
AUTORTFM_DISABLE uint64_t GetProcessId();

// Copies the full path of this process's working directory, which every
// relative path is resolved against, into Out, returning false when it does
// not fit or the platform cannot say what it is.
AUTORTFM_DISABLE bool GetWorkingDirectory(char* Out, size_t Capacity);

// The wall-clock time in nanoseconds since the platform's epoch, which together
// with the process identifier makes a name no other process has used.
AUTORTFM_DISABLE uint64_t GetWallClockNanoseconds();

// Reads an environment variable into Buffer, returning false when it is unset or
// does not fit.
AUTORTFM_DISABLE bool GetEnvironmentValue(const char* Name, char* Buffer, size_t Capacity);

// Whether an environment variable is set at all, whatever its value, including
// an empty one.
AUTORTFM_DISABLE bool HasEnvironmentVariable(const char* Name);

// Creates one directory, returning true when it exists afterwards, whether or
// not this call made it.
AUTORTFM_DISABLE bool MakeDirectory(const char* Path);

// An open coverage file. The handles mean whatever the platform makes of them.
struct FFile final
{
	uintptr_t Handle = 0;
	uintptr_t Mapping = 0;
	bool bOpen = false;
};

// Opens the file at Path for reading and writing, creating it empty if it does
// not exist, and leaving the contents of one that does exist as they are.
AUTORTFM_DISABLE bool OpenFile(const char* Path, FFile& Out);

// The file's size in bytes, or 0 when it cannot be determined.
AUTORTFM_DISABLE uint64_t GetFileSize(const FFile& File);

// Reads exactly Size bytes at Offset, returning false on any shorter read.
AUTORTFM_DISABLE bool ReadAt(const FFile& File, uint64_t Offset, void* Data, uint64_t Size);

// Replaces the file at Path, which File has open, with a new empty one, leaving
// File open on the new file. Another process that has the old file mapped must
// not be harmed by this, so where the platform cannot replace a mapped file
// without affecting that mapping, this fails instead. On failure File is closed.
AUTORTFM_DISABLE bool RecreateFile(const char* Path, FFile& File);

// Deletes the file at Path, which nothing in this process may still have open,
// returning false when it could not be deleted.
AUTORTFM_DISABLE bool RemoveFile(const char* Path);

// Gives the file exactly Size bytes, leaving it alone when it already has them,
// and prepares it for mapping.
AUTORTFM_DISABLE bool PrepareFile(FFile& File, uint64_t Size);

// Closes the file. A view mapped from it stays valid, so a file can be closed
// as soon as it is mapped, which keeps a process that loads hundreds of modules
// from holding hundreds of descriptors open.
AUTORTFM_DISABLE void CloseFile(FFile& File);

AUTORTFM_DISABLE bool WriteAt(const FFile& File, uint64_t Offset, const void* Data, uint64_t Size);

// Maps Size bytes of the file at FileOffset as shared, writable memory, so an
// external reader sees every store to it without the process doing any work
// and the record survives a crash. Returns null when no mapping could be made.
AUTORTFM_DISABLE uint8_t* MapView(const FFile& File, uint64_t FileOffset, uint64_t Size);

// Unmaps a view that nothing marks through, such as one mapped only to fold
// marks into an existing file.
AUTORTFM_DISABLE void UnmapView(uint8_t* View, uint64_t Size);

// Writes every store made through a view back to its file, without unmapping
// it. A local file needs no help, but on a file system that writes a mapping
// back lazily, such as a Windows drive mounted into WSL, a reader could
// otherwise see the file as it was before the marks long after the process has
// exited.
AUTORTFM_DISABLE void FlushView(uint8_t* View, uint64_t Size);

// Hands back the memory of a flag array that the bias has made unreachable.
// Does nothing where the platform cannot release it.
AUTORTFM_DISABLE void ReleaseBitmapPages(uint8_t* Start, uint64_t Size);

// Arranges for Prepare to run in the parent just before every fork, and for
// Parent and Child to run just after it in the parent and in the child. Does
// nothing where the platform has no fork.
AUTORTFM_DISABLE void InstallForkHandlers(void (*Prepare)(), void (*Parent)(), void (*Child)());

AUTORTFM_DISABLE inline uint64_t AlignUp(uint64_t Value, uint64_t Alignment)
{
	return (Value + Alignment - 1) / Alignment * Alignment;
}

AUTORTFM_DISABLE inline uint64_t AlignDown(uint64_t Value, uint64_t Alignment)
{
	return Value / Alignment * Alignment;
}

}  // namespace AutoRTFM::Coverage

#endif  // AUTORTFM_COVERAGE
