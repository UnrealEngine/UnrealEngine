// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Templates/UniquePtr.h"

namespace UE::FileUtilities
{
struct FZipFileMetaData;

/** Options for how ZIP archives are read. */
struct FZipArchiveReaderOptions
{
	// Limits on the sizes declared in the archive, to stop an untrusted archive driving the reader out of memory.
	// By default there are no limits beyond those the reader has always had.

	/** Checked against the archive file's size before the archive's directory is read. */
	uint64 MaxArchiveSize = MAX_int64;
	uint64 MaxEntrySize = MAX_uint64;
	uint64 MaxTotalUncompressedSize = MAX_uint64;
	int32 MaxEntries = MAX_int32;

	/**
	 * Rejects archives and entries that are inconsistent or ambiguous: entries without a declared size or CRC,
	 * data that does not match its declared size or CRC, and entry names that are empty, not valid UTF-8, or
	 * duplicates of another name (including differences only in case).
	 * Off by default so that archives from tools that do not follow the ZIP specification strictly can be read.
	 */
	bool bValidateEntries = false;
};

/** Name and metadata information for an entry in an FZipArchiveReader. Sizes are untrusted declarations, not verified content sizes. */
struct FZipArchiveEntry
{
	FString Name;
	uint64 UncompressedSize = 0;
	uint64 CompressedSize = 0;
};
}

class FOutputDevice;
class IFileHandle;

/** Helper class for reading files from a zip archive. */
class FZipArchiveReader
{
	class FImpl;
	TUniquePtr<FImpl> Impl;

public:
	/**
	 * Constructs the ZipArchive to read from a FileHandle. Takes ownership of the FileHandle
	 * (even if it is corrupt); it will be closed by the destructor.
	 */
	FILEUTILITIES_API FZipArchiveReader(IFileHandle* InFileHandle, FOutputDevice* ErrorHandler = nullptr);
	FILEUTILITIES_API FZipArchiveReader(IFileHandle* InFileHandle, const UE::FileUtilities::FZipArchiveReaderOptions& Options,
		FOutputDevice* ErrorHandler = nullptr);
	FILEUTILITIES_API ~FZipArchiveReader();

	FILEUTILITIES_API bool IsValid() const;

	/** Names come from the archive and may not be valid or safe file system paths. */
	FILEUTILITIES_API TArray<FString> GetFileNames() const;
	/** Entries in the order the archive lists them. Names come from the archive and may not be valid or safe file system paths. */
	FILEUTILITIES_API TArray<UE::FileUtilities::FZipArchiveEntry> GetEntries() const;
	/**
	 * Reads the FileName's entry into OutData. OutData allocation size is not guaranteed tight.
	 * With bValidateEntries, the data must match the entry's declared size and CRC.
	 * If the entry is invalid or not found, OutData and OutMetadata are cleared.
	 */
	FILEUTILITIES_API bool TryReadFile(FStringView FileName, TArray<uint8>& OutData, 
		FOutputDevice* ErrorHandler = nullptr, 
		UE::FileUtilities::FZipFileMetaData* OutMetadata = nullptr
		) const;
};

#endif
