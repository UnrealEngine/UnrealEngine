// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CString.h"
#include "Templates/UnrealTemplate.h"

/** Stores custom error messages from the engine along with an optional system error code that can provider more detailed information */
class FFileSystemError
{
public:
	FFileSystemError() = delete;

	FFileSystemError(const FFileSystemError&) = delete;
	FFileSystemError(FFileSystemError&&) = default;	
	FFileSystemError& operator=(const FFileSystemError&) = delete;
	FFileSystemError& operator=(FFileSystemError&&) = default;

	explicit FFileSystemError(FString&& InErrorMessage, int32 InSystemErrorCode = 0)
		: ErrorMessage(MoveTemp(InErrorMessage))
		, SystemErrorCode(InSystemErrorCode)
	{
	}

	/** Return the error message, if a valid system error code was provided then this will be appended to the end of the message */
	FString GetMessage()
	{
		if (SystemErrorCode != 0)
		{
			TCHAR FormattedErrorMsg[MAX_SPRINTF] = { 0 };
			FPlatformMisc::GetSystemErrorMessage(FormattedErrorMsg, UE_ARRAY_COUNT(FormattedErrorMsg), SystemErrorCode);

			return FString::Printf(TEXT("%s [%s (%d)]"), *ErrorMessage, FormattedErrorMsg, SystemErrorCode);
		}
		else
		{
			return ErrorMessage;
		}
	}

	/** Return the error message, if a valid system error code was provided then this will be appended to the end of the message */
	template <typename CharType>
	friend inline TStringBuilderBase<CharType>& operator<<(TStringBuilderBase<CharType>& Builder, const FFileSystemError& Error)
	{
		TCHAR FormattedErrorMsg[MAX_SPRINTF] = { 0 };
		FPlatformMisc::GetSystemErrorMessage(FormattedErrorMsg, UE_ARRAY_COUNT(FormattedErrorMsg), Error.SystemErrorCode);

		Builder << Error.ErrorMessage << TEXT(" [") << FormattedErrorMsg << TEXT(" (") << Error.SystemErrorCode << TEXT(")]");
		return Builder;
	}

private:
	FString ErrorMessage;
	int32 SystemErrorCode;
};
