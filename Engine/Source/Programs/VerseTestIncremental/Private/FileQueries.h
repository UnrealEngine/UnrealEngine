// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"

#include "IO/IoHash.h"

#include "uLang/Common/Text/UTF8String.h"

// Hash of the file's bytes, zero if it cannot be opened.
// Depends on nothing the session tracks, so the session has to be told when it is out of date.
void FileHashQuery(ICompileContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path);

// The file's bytes. ExpectedHash is FileHashQuery's output for Path. The output is empty if that hash is zero.
void ReadFileQuery(ICompileContext& Context, FOutputHandleUntyped OutHandle, uLang::CUTF8String Path, TCompileHandle<FIoHash> ExpectedHash);
