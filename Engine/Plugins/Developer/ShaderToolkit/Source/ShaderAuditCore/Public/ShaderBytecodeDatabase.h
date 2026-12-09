// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Hash/ShaderHash.h"
#include "Misc/SecureHash.h"
#include "Memory/SharedBuffer.h"
#include "Templates/UniquePtr.h"

class IShaderLibraryInput;
class FSerializedShaderArchive;


/** Lightweight per-shader metadata for on-demand reads from a selected input. */
struct FShaderBytecodeInfo
{
	uint32 CompressedSize = 0;		// On-disk (compressed) size in bytes
	uint32 UncompressedSize = 0;	// Full size after decompression (includes SRT + code + optional)
	uint8 Frequency = 0;			// EShaderFrequency value

	// Where to find the bytecode in the owning input
	uint16 ArchiveIndex = 0;		// Index into FShaderBytecodeDatabase::Archives
	uint16 ArchiveCount = 1;			// Number of archives containing this shader (for duplication tracking)
};

/**
 * Public metadata summary for one selected shader source. The input and code
 * ownership remain private to the database.
 */
struct FShaderArchiveSource
{
	FString DisplayName;
	FString FilePath; // Empty for a non-file source.
	const FSerializedShaderArchive* Metadata = nullptr; // Borrowed until database reset/destruction.
};

/**
 * A database that maps OutputHash -> shader metadata (and optionally bytecode).
 *
 * Import retains metadata from ordinary archives or an explicitly selected input.
 * Code is acquired on demand as owning shared buffers. OutputHash is the logical
 * shader identity shared by stable keys and the input metadata.
 *
 * Thread safety: Import methods require exclusive access to the database.
 * After import, Find() is safe for concurrent reads.
 */
class FShaderBytecodeDatabase
{
public:
	SHADERAUDITCORE_API FShaderBytecodeDatabase();
	SHADERAUDITCORE_API ~FShaderBytecodeDatabase();

	/** Load headers from all .ushaderbytecode files in a directory. Returns number of files loaded. */
	SHADERAUDITCORE_API int32 ImportDirectory(const FString& DirectoryPath);

	/** Load a single .ushaderbytecode file's header. Returns number of new shaders added. */
	int32 ImportShaderArchive(const FString& FilePath);

	/** Own a selected metadata/code input. SourceName is a display label, never a file path. */
	SHADERAUDITCORE_API int32 ImportShaderInput(TUniquePtr<IShaderLibraryInput> Input, const FString& SourceName);

	/** Look up a shader by OutputHash. Returns nullptr if not found. */
	const FShaderBytecodeInfo* Find(const FShaderHash& Hash) const;

	/** Total number of unique shaders in the database. */
	int32 Num() const { return Entries.Num(); }

	/** OutputHashes of every shader in the database. */
	TArray<FShaderHash> GetHashes() const
	{
		TArray<FShaderHash> Hashes;
		Entries.GenerateKeyArray(Hashes);
		return Hashes;
	}

	/** Total number of selected archive sources. */
	int32 NumArchives() const { return Archives.Num(); }

	/** Clear all data. */
	void Reset();

	/**
	 * Read compressed shader blobs for the given set of OutputHashes.
	 * Only inputs containing wanted hashes are read. Ordinary file requests retain
	 * offset order for sequential I/O. Hashes not in the database
	 * are silently skipped. Pass an empty view to read every shader in the database.
	 * Returned buffers own their backing storage and remain compressed.
	 */
	int32 ReadCompressedBlobs(TConstArrayView<FShaderHash> WantedHashes, TMap<FShaderHash, FSharedBuffer>& OutBlobs, std::atomic<int32>* OutArchivesDone = nullptr) const;

	/** Convenience: read every shader in the database. Thin wrapper over ReadCompressedBlobs. */
	int32 ReadAllCompressedBlobs(TMap<FShaderHash, FSharedBuffer>& OutBlobs, std::atomic<int32>* OutArchivesDone = nullptr) const
	{
		return ReadCompressedBlobs({}, OutBlobs, OutArchivesDone);
	}

	/** Access to the archive sources (for on-demand bytecode loading). */
	const TArray<FShaderArchiveSource>& GetArchives() const { return Archives; }

private:

	struct FEntry : FShaderBytecodeInfo
	{
		int32 ShaderIndex = INDEX_NONE; // Index in the owning input metadata.
	};

	TArray<FShaderArchiveSource> Archives;
	TArray<TUniquePtr<IShaderLibraryInput>> Inputs;
	TMap<FShaderHash, FEntry> Entries;
};
