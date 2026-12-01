// Copyright Epic Games, Inc. All Rights Reserved.

#include "QueryEngine/FileQueries.h"

#include "QueryEngine/QueryFileSystem.h"
#include "QueryEngine/QueryRegistry.h"

#include "Containers/Array.h"
#include "Logging/LogMacros.h"
#include "Misc/CString.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseFileQueries, Display, All);

// 1 - initial version
static const FQueryRegistration GFileHashQueryRegistration(&FileHashQuery, "FileHashQuery", 1, EQueryValidation::External);
// 1 - initial version
// 2 - a file that cannot be read gives an empty handle even if its size was known
static const FQueryRegistration GReadFileQueryRegistration(&ReadFileQuery, "ReadFileQuery", 2);

// 1 - initial version
static const FQueryRegistration GDirectoryHashQueryRegistration(&DirectoryHashQuery, "DirectoryHashQuery", 1, EQueryValidation::External);
// 1 - initial version
static const FQueryRegistration GDirectoryListingQueryRegistration(&DirectoryListingQuery, "DirectoryListingQuery", 1);

// False if the directory cannot be enumerated
static bool ScanDirectory(IQueryContext& Context, const uLang::CUTF8String& Path, bool bRecurse, FDirectoryListing& OutListing)
{
	const bool bScanned = Context.GetFileSystem().ScanDirectory(Path, bRecurse, [&OutListing](const char* Name, const char* DirPath, bool bIsDirectory)
	{
		OutListing.Entries.Add(FDirectoryEntry{uLang::CUTF8String(Name), uLang::CUTF8String(DirPath), bIsDirectory});
	});

	// The file system gives no order, and the hash needs one.
	OutListing.Entries.Sort([](const FDirectoryEntry& A, const FDirectoryEntry& B)
	{
		const int32 DirOrder = FCStringAnsi::Strcmp(A.DirPath.AsCString(), B.DirPath.AsCString());
		return DirOrder != 0 ? DirOrder < 0 : FCStringAnsi::Strcmp(A.Name.AsCString(), B.Name.AsCString()) < 0;
	});
	return bScanned;
}

void DirectoryHashQuery(IQueryContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path, bool bRecurse)
{
	// Until hashes are supplied from outside, the only way to get one is to scan the directory.
	FDirectoryListing Listing;
	if (!ScanDirectory(Context, Path, bRecurse, Listing))
	{
		OutHandle.Finalize(FIoHash());
		return;
	}

	// The content hash DirectoryListingQuery's output gets
	const TArray64<uint8> Blob = SaveNessBlob(Listing);
	OutHandle.Finalize(FIoHash::HashBuffer(Blob.GetData(), static_cast<uint64>(Blob.Num())));
}

void DirectoryListingQuery(IQueryContext& Context, TOutputHandle<FDirectoryListing> OutHandle, uLang::CUTF8String Path, bool bRecurse, TQueryHandle<FIoHash> ExpectedHash)
{
	const FIoHash Expected = *ExpectedHash.Get();
	if (Expected.IsZero())
	{
		OutHandle.FinalizeEmpty();
		return;
	}

	FDirectoryListing Listing;
	if (!ScanDirectory(Context, Path, bRecurse, Listing))
	{
		// The directory went away after it was hashed. Stands in for aborting the query.
		UE_LOGF(LogVerseFileQueries, Error, "Could not enumerate `%s`, which was hashed earlier.", Path.AsCString());
		OutHandle.FinalizeEmpty();
		return;
	}

	// As ReadFileQuery: a directory that changed after it was hashed is only logged for now.
	OutHandle.Finalize(MoveTemp(Listing));
	const FIoHash ActualHash = OutHandle.GetContentHash();
	if (ActualHash != Expected)
	{
		UE_LOGF(LogVerseFileQueries, Error, "`%s` was enumerated at hash %ls, but its hash was %ls when requested.", Path.AsCString(), *LexToString(ActualHash), *LexToString(Expected));
	}
}

void FileHashQuery(IQueryContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path)
{
	// Until hashes are supplied from outside, the only way to get one is to read the file.
	TArray<uint8> Bytes;
	const bool bRead = Context.GetFileSystem().ReadFile(Path, [&Bytes](uint64 NumBytes) -> void*
	{
		Bytes.SetNumUninitialized(static_cast<int32>(NumBytes));
		return Bytes.GetData();
	});

	// A zero hash stands for a file that cannot be read
	OutHandle.Finalize(bRead ? FIoHash::HashBuffer(Bytes.GetData(), static_cast<uint64>(Bytes.Num())) : FIoHash());
}

void ReadFileQuery(IQueryContext& Context, FOutputHandleUntyped OutHandle, uLang::CUTF8String Path, TQueryHandle<FIoHash> ExpectedHash)
{
	const FIoHash Expected = *ExpectedHash.Get();
	if (Expected.IsZero())
	{
		OutHandle.FinalizeEmpty();
		return;
	}

	TArray64<uint8> Bytes;
	const bool bRead = Context.GetFileSystem().ReadFile(Path, [&Bytes](uint64 NumBytes) -> void*
	{
		Bytes.SetNumUninitialized(static_cast<int64>(NumBytes));
		return Bytes.GetData();
	});

	if (!bRead)
	{
		// The file went away after it was hashed. Stands in for aborting the query.
		UE_LOGF(LogVerseFileQueries, Error, "Could not read `%s`, which was hashed earlier.", Path.AsCString());
		OutHandle.FinalizeEmpty();
		return;
	}

	// Detect if the file changed after it was hashed as that would inject nondeterminism. Only logged for now.
	// The content hash of raw bytes is the hash of the file, so finalizing is the one hash pass.
	OutHandle.FinalizeBytes(MoveTemp(Bytes));
	const FIoHash ActualHash = OutHandle.GetContentHash();
	if (ActualHash != Expected)
	{
		UE_LOGF(LogVerseFileQueries, Error, "`%s` was read at hash %ls, but its hash was %ls when requested.", Path.AsCString(), *LexToString(ActualHash), *LexToString(Expected));
	}
}
