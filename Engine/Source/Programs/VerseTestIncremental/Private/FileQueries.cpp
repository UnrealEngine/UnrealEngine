// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileQueries.h"

#include "CompileFileSystem.h"
#include "QueryRegistry.h"

#include "Containers/Array.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseFileQueries, Display, All);

// 1 - initial version
static const FQueryRegistration GFileHashQueryRegistration(&FileHashQuery, "FileHashQuery", 1, EQueryValidation::External);
// 1 - initial version
// 2 - a file that cannot be read gives an empty handle even if its size was known
static const FQueryRegistration GReadFileQueryRegistration(&ReadFileQuery, "ReadFileQuery", 2);

void FileHashQuery(ICompileContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path)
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

void ReadFileQuery(ICompileContext& Context, FOutputHandleUntyped OutHandle, uLang::CUTF8String Path, TCompileHandle<FIoHash> ExpectedHash)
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
