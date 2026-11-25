// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

#include "uLang/Common/Text/UTF8String.h"

struct FFileContents
{
	bool bValid = false;
	TArray<uint8> Bytes;
	FString Error;
};

void ReadFileQuery(ICompileContext& Context, TOutputHandle<FFileContents> OutHandle, uLang::CUTF8String Path);
