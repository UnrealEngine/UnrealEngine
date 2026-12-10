// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Templates/Function.h"

#include "uLang/Common/Text/UTF8String.h"

// What a read or scan is for. Hashing stands in for a service that supplies hashes, so it does not count as file system work.
enum class EFileAccess : uint8
{
	Contents,
	Hash,
};

class IQueryFileSystem
{
public:
	virtual ~IQueryFileSystem() = default;

	/** Returns the memory to read NumBytes into. */
	using FAllocator = TFunctionRef<void*(uint64 NumBytes)>;

	/** False if the file cannot be opened. Allocator is not called for a zero-length file. */
	virtual bool ReadFile(const uLang::CUTF8String& Filename, EFileAccess Access, FAllocator Allocator) = 0;

	/** DirPath is the directory that holds the entry. */
	using FDirectoryVisitor = TFunctionRef<void(const char* Name, const char* DirPath, bool bIsDirectory)>;

	/** False if the directory cannot be enumerated. The order of the entries is not defined. */
	virtual bool ScanDirectory(const uLang::CUTF8String& Directory, bool bRecurse, EFileAccess Access, FDirectoryVisitor Visitor) = 0;
};
