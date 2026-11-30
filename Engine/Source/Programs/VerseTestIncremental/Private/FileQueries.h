// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"
#include "NessCoreBindings.h"
#include "NessCtti.h"

#include "Containers/Array.h"
#include "IO/IoHash.h"

#include "uLang/Common/Text/UTF8String.h"

// Hash of the file's bytes, zero if it cannot be opened.
// Depends on nothing the session tracks, so the session has to be told when it is out of date.
void FileHashQuery(ICompileContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path);

// The file's bytes. ExpectedHash is FileHashQuery's output for Path. The output is empty if that hash is zero.
void ReadFileQuery(ICompileContext& Context, FOutputHandleUntyped OutHandle, uLang::CUTF8String Path, TCompileHandle<FIoHash> ExpectedHash);

struct FDirectoryEntry
{
	uLang::CUTF8String Name;
	uLang::CUTF8String DirPath; // The directory that holds it
	bool bIsDirectory = false;
};
NESS_REFLECT_STRUCT(, FDirectoryEntry, void, Name, DirPath, bIsDirectory);

struct FDirectoryListing
{
	// Sorted by DirPath, then Name
	TArray<FDirectoryEntry> Entries;
};
NESS_REFLECT_STRUCT(, FDirectoryListing, void, Entries);

// Hash of the directory's saved FDirectoryListing, zero if it cannot be enumerated.
// Depends on nothing the session tracks, so the session has to be told when it is out of date.
void DirectoryHashQuery(ICompileContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path, bool bRecurse);

// The directory's entries. ExpectedHash is DirectoryHashQuery's output for Path and bRecurse. The output is empty if that hash is zero.
void DirectoryListingQuery(ICompileContext& Context, TOutputHandle<FDirectoryListing> OutHandle, uLang::CUTF8String Path, bool bRecurse, TCompileHandle<FIoHash> ExpectedHash);
