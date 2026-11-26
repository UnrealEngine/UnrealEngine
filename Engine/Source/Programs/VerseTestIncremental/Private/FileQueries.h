// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"

#include "uLang/Common/Text/UTF8String.h"

struct FFileContents
{
	bool bValid = false;
	TArray<uint8> Bytes;
	FString Error;
};

// Hash of the file's bytes, zero if it cannot be opened.
// Depends on nothing the session tracks, so the session has to be told when it is out of date.
void FileHashQuery(ICompileContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path);

// ExpectedHash is FileHashQuery's output for Path.
void ReadFileAtHashQuery(ICompileContext& Context, TOutputHandle<FFileContents> OutHandle, uLang::CUTF8String Path, TCompileHandle<FIoHash> ExpectedHash);
