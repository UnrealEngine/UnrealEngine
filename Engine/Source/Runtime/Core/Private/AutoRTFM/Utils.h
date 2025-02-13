// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/AutoRTFM.h"

#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogAutoRTFM, Display, All)

extern "C" UE_AUTORTFM_API void autortfm_report_error(const UE_AUTORTFM_TCHAR* const Message);

namespace AutoRTFM
{

[[noreturn]] inline void InternalUnreachable() //-V1082 Silence PVS [[noreturn]] false positive warning
{
	LowLevelFatalError(TEXT("Unreachable encountered!"));

#if defined(_MSC_VER) && !defined(__clang__)
    __assume(false);
#else
    __builtin_unreachable();
#endif
}

FString GetFunctionDescription(void* FunctionPtr);

template<typename TReturnType, typename... TParameterTypes>
FString GetFunctionDescription(TReturnType (*FunctionPtr)(TParameterTypes...))
{
    return GetFunctionDescription(reinterpret_cast<void*>(FunctionPtr));
}

// We use a special calling convention for this call to minimize
// the cost of calling this function (which is super unlikely to
// be called because it is the asserting true codepath, EG. only
// fatal process destroying explosions happen here).
#if UE_AUTORTFM
[[clang::preserve_most]]
#endif
[[noreturn]] FORCENOINLINE inline void DoAssert(void(*Logger)()) //-V1082 Silence PVS [[noreturn]] false positive warning
{
	Logger();

#if defined(_MSC_VER) && !defined(__clang__)
	__assume(false);
#else
	__builtin_unreachable();
#endif
}

// We use a special calling convention for this call to minimize
// the cost of calling this function (which is super unlikely to
// be called because it is the expecting true codepath, EG. only
// things we don't expect to happen get here).
#if UE_AUTORTFM
[[clang::preserve_most]]
#endif
FORCENOINLINE inline void DoExpect(void(*Logger)())
{
	Logger();
}

} // namespace AutoRTFM

// This is all a bit funky - but for good reason! We want `ASSERT`
// to be as close to *zero* cost if the assert wouldn't trigger.
// We will always pay the cost of the unlikely branch, but we need
// to make the body of taking the assert happen in another function
// so as not to affect codegen, register allocation, and stack
// reservation. But we also want the `ASSERT` to give us accurate
// `__FILE__` and `__LINE__` information for the line that it was
// triggered on. So what we do is have a lambda at the line that
// actually does the assert (but crucially gets the correct file
// and line numbers), but then pass this to another function
// `DoAssert` which has a special calling convention that makes
// the caller as optimal as possible (at the expense of the callee).
#define ASSERT(exp) \
	if (UNLIKELY(!(exp))) \
	{ \
		auto Lambda = [] \
		{ \
			FDebug::DumpStackTraceToLog(TEXT("AutoRTFM assert backtrace"), ELogVerbosity::Error); \
			UE_LOG(LogAutoRTFM, Fatal, TEXT("AutoRTFM assert %s!"), TEXT(#exp)); \
		}; \
		AutoRTFM::DoAssert(Lambda); \
	}

// Same funkiness as ASSERT, except that it doesn't cause a fatal error.
// TODO: Maybe upgrade the Display -> Warning?
#define EXPECT(exp) \
	if (UNLIKELY(!(exp))) \
	{ \
		auto Lambda = [] \
		{ \
			FDebug::DumpStackTraceToLog(TEXT("AutoRTFM expect backtrace"), ELogVerbosity::Display); \
			UE_LOG(LogAutoRTFM, Display, TEXT("AutoRTFM expect %s!"), TEXT(#exp)); \
		}; \
		AutoRTFM::DoExpect(Lambda); \
	}

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define AUTORTFM_NO_ASAN [[clang::no_sanitize("address")]]
#endif
#endif

#if !defined(AUTORTFM_NO_ASAN)
#define AUTORTFM_NO_ASAN
#endif

#if defined(__clang__)
#define AUTORTFM_MUST_TAIL [[clang::musttail]]
#endif

#if !defined(AUTORTFM_MUST_TAIL)
#define AUTORTFM_MUST_TAIL
#endif
