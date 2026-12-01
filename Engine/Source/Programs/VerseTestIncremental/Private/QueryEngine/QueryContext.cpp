// Copyright Epic Games, Inc. All Rights Reserved.

#include "QueryEngine/QueryContext.h"

#include "QueryEngine/FileQueries.h"

#include "uLang/Common/Text/FilePathUtils.h"

IQueryContext* GCurrentQueryContext = nullptr;

TQueryHandleUntyped IQueryContext::ReadFile(const uLang::CUTF8String& Path)
{
	const uLang::CUTF8String NormalizedPath = uLang::FilePathUtils::NormalizePath(Path);

	const TQueryHandle<FIoHash> Hash = Execute(FileHashQuery, NormalizedPath);
	return Execute(ReadFileQuery, NormalizedPath, Hash);
}

TQueryHandle<FDirectoryListing> IQueryContext::ListDirectory(const uLang::CUTF8String& Path, bool bRecurse)
{
	const uLang::CUTF8String NormalizedPath = uLang::FilePathUtils::NormalizePath(Path);

	const TQueryHandle<FIoHash> Hash = Execute(DirectoryHashQuery, NormalizedPath, bRecurse);
	return Execute(DirectoryListingQuery, NormalizedPath, bRecurse, Hash);
}
