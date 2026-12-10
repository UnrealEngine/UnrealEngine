// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"

namespace ASDTool
{

// BuildPatchServices chunking for BPT delivery. BPS includes stay in the .cpp so publication code
// only sees these plain structs.

/** BPS chunk window for PSDB packages. */
inline constexpr uint32 PSDBChunkWindowSize = 4u * 1024u * 1024u;

struct FPSDBChunkRequest
{
	FString InputFile;         // Absolute path of the file to package (the PSDB as published, compressed or not)
	int64   InputSize = 0;     // Expected size of InputFile
	FIoHash InputId;           // Hash of InputFile; names the scratch dir and becomes the BPS build version
	FString ScratchRoot;       // Run-owned absolute directory; must not contain or sit under InputFile's directory
	// Absolute package directory for a .manifest hash. Publication returns a scratch folder named like
	// its final PSDBData/<PublishFolderId> folder and moves it there after the last withhold.
	TFunction<FString(const FIoHash& ManifestId)> MakePackageDirectory;
};

struct FPSDBChunkResult
{
	FString ManifestPath;      // MakePackageDirectory(ManifestId)/<InputName>.manifest
	FIoHash ManifestId;        // Hash of the .manifest bytes
	int64   ManifestSize = 0;
	double  ChunkSeconds = 0.0;
};

/** Chunk one file into a BPT package: a BPS manifest naming exactly that file, plus its chunks. The
 *  package is built in scratch and moved to MakePackageDirectory(ManifestId) once the .manifest hash
 *  is known, so that directory only ever holds a complete package. It is keyed by the .manifest hash,
 *  not the input hash: chunk GUIDs are random, so rechunking the same input yields another package.
 *  An existing destination is an error. Does not delete InputFile. Loads BuildPatchServices, so call
 *  it on the game thread. Logs and returns false on failure. */
bool ChunkPSDBForBpt(const FPSDBChunkRequest& Request, FPSDBChunkResult& OutResult);

/** List the chunk files of the package whose .manifest is ManifestPath. Succeeds only when the
 *  manifest names exactly LogicalName, the package directory holds every chunk it references and
 *  nothing else, and every chunk passes BuildPatchServices' data verification. Loads
 *  BuildPatchServices, so call it on the game thread. Logs and returns false otherwise. */
bool ListPSDBPackageChunks(const FString& ManifestPath, const FString& LogicalName, TArray<FString>& OutChunkPaths);

/** Move a finished package directory to Destination (whose parent is created), retrying transient
 *  sharing errors. Across volumes it copies next to Destination and renames, so Destination never
 *  holds a partial package. Fails if Destination exists. Logs and returns false on failure. */
bool MovePSDBPackageDirectory(const FString& Destination, const FString& Source);

} // namespace ASDTool
