// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileQueries.h"

#include "CompileFileSystem.h"

void ReadFileQuery(ICompileContext& Context, TOutputHandle<FFileContents> OutHandle, uLang::CUTF8String Path)
{
	FFileContents* Contents = OutHandle.Allocate();

	TValueOrError<TArray<uint8>, FString> Result = Context.GetFileSystem().ReadFile(Path);
	if (Result.HasValue())
	{
		Contents->bValid = true;
		Contents->Bytes = Result.StealValue();
	}
	else
	{
		Contents->Error = Result.StealError();
	}
}
