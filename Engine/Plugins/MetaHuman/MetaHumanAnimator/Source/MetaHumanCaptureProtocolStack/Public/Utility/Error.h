// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS
#include "Error/Result.h"
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#define UE_API METAHUMANCAPTUREPROTOCOLSTACK_API

class UE_DEPRECATED(5.7, "Capture Protocol Stack in MetaHuman is deprecated. This functionality is now available in the CaptureManagerCore/CaptureProtocolStack module")FCaptureProtocolError
{
public:

	UE_API FCaptureProtocolError();
	UE_API FCaptureProtocolError(FString InMessage, int32 InCode = 0);

	FCaptureProtocolError(const FCaptureProtocolError& InOther) = default;
	FCaptureProtocolError(FCaptureProtocolError&& InOther) = default;

	FCaptureProtocolError& operator=(const FCaptureProtocolError& InOther) = default;
	FCaptureProtocolError& operator=(FCaptureProtocolError&& InOther) = default;

	UE_API const FString& GetMessage() const;
	UE_API int32 GetCode() const;

private:

	FString Message;
	int32 Code;
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
template <typename ValueType>
using TProtocolResult = TResult<ValueType, FCaptureProtocolError>;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#define CPS_CHECK_VOID_RESULT(Function)                        \
if (TProtocolResult<void> Result = Function; Result.IsError()) \
{                                                              \
	PRAGMA_DISABLE_DEPRECATION_WARNINGS                        \
	return Result.ClaimError();                                \
	PRAGMA_ENABLE_DEPRECATION_WARNINGS                         \
}

#undef UE_API
