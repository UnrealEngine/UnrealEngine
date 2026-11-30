// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileContext.h"

#include "FileQueries.h"

#include "uLang/Common/Text/FilePathUtils.h"

ICompileContext* GCurrentCompileContext = nullptr;

TCompileHandleUntyped ICompileContext::ReadFile(const uLang::CUTF8String& Path)
{
	const uLang::CUTF8String NormalizedPath = uLang::FilePathUtils::NormalizePath(Path);

	const TCompileHandle<FIoHash> Hash = Execute(FileHashQuery, NormalizedPath);
	return Execute(ReadFileQuery, NormalizedPath, Hash);
}

TCompileHandle<FDirectoryListing> ICompileContext::ListDirectory(const uLang::CUTF8String& Path, bool bRecurse)
{
	const uLang::CUTF8String NormalizedPath = uLang::FilePathUtils::NormalizePath(Path);

	const TCompileHandle<FIoHash> Hash = Execute(DirectoryHashQuery, NormalizedPath, bRecurse);
	return Execute(DirectoryListingQuery, NormalizedPath, bRecurse, Hash);
}
