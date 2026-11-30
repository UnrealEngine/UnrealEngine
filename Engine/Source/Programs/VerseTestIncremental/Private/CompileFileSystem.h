// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Templates/Function.h"

#include "uLang/Common/Text/UTF8String.h"

class ICompileFileSystem
{
public:
	virtual ~ICompileFileSystem() = default;

	/** Returns the memory to read NumBytes into. */
	using FAllocator = TFunctionRef<void*(uint64 NumBytes)>;

	/** False if the file cannot be opened. Allocator is not called for a zero-length file. */
	virtual bool ReadFile(const uLang::CUTF8String& Filename, FAllocator Allocator) = 0;

	/** DirPath is the directory that holds the entry. */
	using FDirectoryVisitor = TFunctionRef<void(const char* Name, const char* DirPath, bool bIsDirectory)>;

	/** False if the directory cannot be enumerated. The order of the entries is not defined. */
	virtual bool ScanDirectory(const uLang::CUTF8String& Directory, bool bRecurse, FDirectoryVisitor Visitor) = 0;
};
