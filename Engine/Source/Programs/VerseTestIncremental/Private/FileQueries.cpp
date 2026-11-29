// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileQueries.h"

#include "CompileFileSystem.h"
#include "QueryRegistry.h"

#include "Containers/Array.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseFileQueries, Display, All);

// 1 - initial version
static const FQueryRegistration GFileHashQueryRegistration(&FileHashQuery, "FileHashQuery", 1);
// 1 - initial version
static const FQueryRegistration GReadFileQueryRegistration(&ReadFileQuery, "ReadFileQuery", 1);

void FileHashQuery(ICompileContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path)
{
	FIoHash* Hash = OutHandle.Allocate();

	// Until hashes are supplied from outside, the only way to get one is to read the file.
	TArray<uint8> Bytes;
	const bool bRead = Context.GetFileSystem().ReadFile(Path, [&Bytes](uint64 NumBytes) -> void*
	{
		Bytes.SetNumUninitialized(static_cast<int32>(NumBytes));
		return Bytes.GetData();
	});

	if (bRead)
	{
		*Hash = FIoHash::HashBuffer(Bytes.GetData(), static_cast<uint64>(Bytes.Num()));
	}
}

void ReadFileQuery(ICompileContext& Context, FOutputHandleUntyped OutHandle, uLang::CUTF8String Path, TCompileHandle<FIoHash> ExpectedHash)
{
	const FIoHash Expected = *ExpectedHash.Get();
	if (Expected.IsZero())
	{
		OutHandle.FinalizeEmpty();
		return;
	}

	// The file is read straight into the slot.
	bool bAllocated = false;
	const bool bRead = Context.GetFileSystem().ReadFile(Path, [&OutHandle, &bAllocated](uint64 NumBytes) -> void*
	{
		bAllocated = true;
		return OutHandle.AllocateBytes(NumBytes).GetData();
	});

	if (!bRead)
	{
		// The file went away after it was hashed. Stands in for aborting the query.
		UE_LOGF(LogVerseFileQueries, Error, "Could not read `%s`, which was hashed earlier.", Path.AsCString());
		if (!bAllocated)
		{
			OutHandle.FinalizeEmpty();
		}
		return;
	}

	if (!bAllocated)
	{
		// A zero-length file
		OutHandle.AllocateBytes(0);
	}

	// Detect if the file changed after it was hashed as that would inject nondeterminism. Only logged for now.
	// The content hash of raw bytes is the hash of the file, so finalizing is the one hash pass.
	OutHandle.Finalize();
	const FIoHash ActualHash = OutHandle.GetContentHash();
	if (ActualHash != Expected)
	{
		UE_LOGF(LogVerseFileQueries, Error, "`%s` was read at hash %ls, but its hash was %ls when requested.", Path.AsCString(), *LexToString(ActualHash), *LexToString(Expected));
	}
}
