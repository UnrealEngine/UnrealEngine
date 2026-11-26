// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileQueries.h"

#include "CompileFileSystem.h"

#include "Containers/StringConv.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseFileQueries, Display, All);

void FileHashQuery(ICompileContext& Context, TOutputHandle<FIoHash> OutHandle, uLang::CUTF8String Path)
{
	FIoHash* Hash = OutHandle.Allocate();

	// Until hashes are supplied from outside, the only way to get one is to read the file.
	const TValueOrError<TArray<uint8>, FString> Result = Context.GetFileSystem().ReadFile(Path);
	if (Result.HasValue())
	{
		*Hash = FIoHash::HashBuffer(Result.GetValue().GetData(), static_cast<uint64>(Result.GetValue().Num()));
	}
}

void ReadFileAtHashQuery(ICompileContext& Context, TOutputHandle<FFileContents> OutHandle, uLang::CUTF8String Path, TCompileHandle<FIoHash> ExpectedHash)
{
	FFileContents* Contents = OutHandle.Allocate();

	const FIoHash Expected = *ExpectedHash.Get();
	if (Expected.IsZero())
	{
		Contents->Error = FString::Printf(TEXT("Could not open `%s`."), UTF8_TO_TCHAR(Path.AsCString()));
		return;
	}

	TValueOrError<TArray<uint8>, FString> Result = Context.GetFileSystem().ReadFile(Path);
	if (!Result.HasValue())
	{
		Contents->Error = Result.StealError();
		return;
	}

	Contents->bValid = true;
	Contents->Bytes = Result.StealValue();

	// Detect if the file changed after it was hashed as that would inject nondeterminism. Only logged for now.
	const FIoHash ActualHash = FIoHash::HashBuffer(Contents->Bytes.GetData(), static_cast<uint64>(Contents->Bytes.Num()));
	if (ActualHash != Expected)
	{
		UE_LOGF(LogVerseFileQueries, Error, "`%s` was read at hash %ls, but its hash was %ls when requested.", Path.AsCString(), *LexToString(ActualHash), *LexToString(Expected));
	}
}
