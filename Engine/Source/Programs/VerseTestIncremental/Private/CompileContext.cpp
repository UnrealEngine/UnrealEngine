// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileContext.h"

#include "FileQueries.h"

#include "uLang/Common/Text/FilePathUtils.h"

ICompileContext* GCurrentCompileContext = nullptr;

TCompileHandle<FFileContents> ICompileContext::ReadFile(const uLang::CUTF8String& Path)
{
	const uLang::CUTF8String NormalizedPath = uLang::FilePathUtils::NormalizePath(Path);

	const TCompileHandle<FIoHash> Hash = Execute(FileHashQuery, NormalizedPath);
	return Execute(ReadFileAtHashQuery, NormalizedPath, Hash);
}
