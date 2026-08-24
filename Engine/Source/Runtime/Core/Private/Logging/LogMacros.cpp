// Copyright Epic Games, Inc. All Rights Reserved.

#include "Logging/LogMacros.h"
#include "CoreGlobals.h"
#include "HAL/Platform.h"
#include "HAL/PlatformMallocCrash.h"
#include "Misc/ScopeLock.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/FeedbackContext.h"
#include "Misc/VarargsHelper.h"
#include "Stats/Stats.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "AutoRTFM.h"

void StaticFailDebugV(const TCHAR* Error, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* DescriptionFormat, va_list DescriptionArgs);

CSV_DEFINE_CATEGORY(FMsgLogf, true);

FORCENOINLINE void FMsg::LogfImpl(const ANSICHAR* File, int32 Line, const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, ...)
{
	va_list Args;
	va_start(Args, Fmt);
	LogV(File, Line, Category.GetCategoryName(), Verbosity, Fmt, Args, PLATFORM_RETURN_ADDRESS());
	va_end(Args);
}

FORCENOINLINE void FMsg::LogfImpl(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, ...)
{
	va_list Args;
	va_start(Args, Fmt);
	LogV(File, Line, Category, Verbosity, Fmt, Args, PLATFORM_RETURN_ADDRESS());
	va_end(Args);
}

FORCENOINLINE void FMsg::LogV(const ANSICHAR* File, int32 Line, const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, va_list Args, void* ReturnAddress)
{
	LogV(File, Line, Category.GetCategoryName(), Verbosity, Fmt, Args, ReturnAddress ? ReturnAddress : PLATFORM_RETURN_ADDRESS());
}

FORCENOINLINE void FMsg::LogV(const ANSICHAR* File, int32 Line, const FLogCategoryName& Category, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, va_list Args, void* ReturnAddress)
{
	if (LIKELY(Verbosity != ELogVerbosity::Fatal))
	{
#if !NO_LOGGING
		QUICK_SCOPE_CYCLE_COUNTER(STAT_FMsgLogf);

		FOutputDevice* OutputDevice = GLog;
		switch (Verbosity)
		{
		case ELogVerbosity::Error:
		case ELogVerbosity::Warning:
		case ELogVerbosity::Display:
		case ELogVerbosity::SetColor:
			if (FOutputDevice* Warn = GWarn)
			{
				OutputDevice = Warn;
			}
			break;
		default:
			break;
		}

		GrowableLogfV(Fmt, Args, [OutputDevice, Verbosity, &Category](const TCHAR* Message)
		{
			OutputDevice->Serialize(Message, Verbosity, Category);
		});

	#if CSV_PROFILER_STATS
		// Only update the CSV stat if we're not crashing, otherwise things can get messy
		if (LIKELY(!FPlatformMallocCrash::IsActive()))
		{
			CSV_CUSTOM_STAT(FMsgLogf, FMsgLogfCount, 1, ECsvCustomStatOp::Accumulate);
		}
	#endif
#endif // !NO_LOGGING
	}
	else
	{
		void* const ProgramCounter = ReturnAddress ? ReturnAddress : PLATFORM_RETURN_ADDRESS();
		StaticFailDebugV(TEXT("Fatal error:"), File, Line, ProgramCounter, Fmt, Args);
		UE_DEBUG_BREAK_AND_PROMPT_FOR_REMOTE();
		FDebug::ProcessFatalError(ProgramCounter);
	}
}

void FMsg::SendNotificationString(const TCHAR* Message)
{
	FPlatformMisc::LowLevelOutputDebugString(Message);
}

void VARARGS FMsg::SendNotificationStringfImpl(const TCHAR* Fmt, ...)
{
	GROWABLE_LOGF(FPlatformMisc::LowLevelOutputDebugString(Buffer));
}
