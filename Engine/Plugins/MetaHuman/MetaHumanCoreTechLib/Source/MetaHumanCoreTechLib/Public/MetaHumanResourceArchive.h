// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"

/**
 * Read-only set of files addressed by archive-relative paths using '/' separators (e.g. "subdir/file.bin").
 * Lets a whole directory ship as one file; mount it with IMetaHumanCoreTechLib::MountResourceArchive.
 * Implementations must be safe to call from multiple threads.
 */
class IMetaHumanResourceArchive
{
public:
	virtual ~IMetaHumanResourceArchive() = default;

	/** Returns the size of the file in bytes, or -1 if the archive does not contain it. */
	virtual int64 GetFileSize(FStringView InRelativePath) const = 0;

	/**
	 * Reads the whole file into OutData, which must be exactly GetFileSize() bytes. Writing into the caller's
	 * buffer lets the caller read straight into memory it hands on, without an intermediate copy.
	 */
	virtual bool ReadFile(FStringView InRelativePath, TArrayView64<uint8> OutData) const = 0;

	/** Returns the archive-relative path of every file in the archive, in no particular order. */
	virtual TArray<FString> GetFileNames() const = 0;
};
