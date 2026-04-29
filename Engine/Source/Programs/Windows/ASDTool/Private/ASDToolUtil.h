// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Process execution
//--------------------------------------------------------------------------------------------------

/** Run a process and capture stdout. Returns exit code.
 *  If bLogOutput is true, logs lines in real-time with progress-line (\r) handling. */
int32 RunProcess(const FString& ExePath, const FString& Args, FString& OutOutput, bool bLogOutput = false);

//--------------------------------------------------------------------------------------------------
// AgilitySDK path helpers
//
// AGILITY_SDK_VERSION_STRING is injected by ASDTool.Build.cs from AgilitySDK.DefaultVersion,
// keeping it in sync with the rest of the engine without hardcoding the version here.
//--------------------------------------------------------------------------------------------------

/** Returns the absolute path to a named file in the AgilitySDK x64 binaries directory, or empty
 *  string if not found. Used for D3D12StateObjectCompiler.exe / .dll and for D3D12Core.dll when
 *  loaded directly (e.g. FSODBFactory::Initialize) bypassing the D3D12SDKPath export. */
FString FindAgilitySDKFile(const FString& Filename);

//--------------------------------------------------------------------------------------------------
// Kraken compression
//
// Files are compressed with Kraken Optimal2 and prefixed with FCompressedHeader.
// The compressed output path is always InputPath + ".oodle".
//--------------------------------------------------------------------------------------------------

/** Header written at the start of every compressed file. */
struct FCompressedHeader
{
	uint32 Magic;            // See PSDB_COMPRESSED_MAGIC / SODB_COMPRESSED_MAGIC
	uint32 Version;          // See COMPRESSED_VERSION
	int64  UncompressedSize;
	int64  CompressedSize;
};

static constexpr uint32 COMPRESSED_VERSION     = 1;
// Magic constants use explicit byte shifts rather than multi-character literals to guarantee
// stable on-disk values regardless of compiler or endianness (multi-char literals are
// implementation-defined in C++ and should not be used for persisted file format identifiers).
static constexpr uint32 PSDB_COMPRESSED_MAGIC  = (uint32('C') << 24) | (uint32('P') << 16) | (uint32('D') << 8) | uint32('B');
static constexpr uint32 SODB_COMPRESSED_MAGIC  = (uint32('C') << 24) | (uint32('S') << 16) | (uint32('D') << 8) | uint32('B');  // Reserved for future SODB compression

/** Compress a file with Kraken Optimal2, writing to FilePath + ".oodle".
 *  Deletes the original file on success. Returns true on success. */
bool CompressFile(const FString& FilePath, uint32 Magic);

/** Decompress a .oodle file into OutputPath.
 *  Creates the output directory if needed. Returns true on success. */
bool DecompressFile(const FString& CompressedPath, const FString& OutputPath, uint32 Magic);

} // namespace ASDTool
