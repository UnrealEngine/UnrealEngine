// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/ValueOrError.h"

#include "uLang/Common/Text/UTF8String.h"

class ICompileFileSystem
{
public:
	virtual ~ICompileFileSystem() = default;

	/** Returns the file's bytes, or an error message. */
	virtual TValueOrError<TArray<uint8>, FString> ReadFile(const uLang::CUTF8String& Filename) = 0;
};
