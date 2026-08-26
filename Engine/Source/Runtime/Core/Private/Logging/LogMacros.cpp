// Copyright Epic Games, Inc. All Rights Reserved.

#include "Logging/LogMacros.h"
#include "Misc/StringBuilder.h"
#include "Misc/VarargsHelper.h"

FORCENOINLINE void VARARGS FMsg::Logf(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, ...)
{
	GROWABLE_LOGF(UE::Logging::DynamicLog(File, Line, Category, Verbosity, PLATFORM_RETURN_ADDRESS(), "%ls", Buffer));
}

FORCENOINLINE void FMsg::LogV(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, va_list Args)
{
	TStringBuilder<256> Message;
	Message.AppendV(Fmt, Args);
	UE::Logging::DynamicLog(File, Line, Category, Verbosity, PLATFORM_RETURN_ADDRESS(), "%ls", *Message);
}

void FMsg::SendNotificationString(const TCHAR* Message)
{
	FPlatformMisc::LowLevelOutputDebugString(Message);
}

void VARARGS FMsg::SendNotificationStringf(const TCHAR* Fmt, ...)
{
	GROWABLE_LOGF(FPlatformMisc::LowLevelOutputDebugString(Buffer));
}
