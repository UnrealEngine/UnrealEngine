// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "HAL/PreprocessorHelpers.h"
#include "Logging/LogVerbosity.h"
#include "Misc/Build.h"
#include "Templates/IsArrayOrRefOfTypeByPredicate.h"
#include "Trace/Config.h"
#include "Trace/Trace.h"
#include "Traits/IsCharEncodingCompatibleWith.h"

#include <atomic>

#if !defined(LOGTRACE_ENABLED)
#if UE_TRACE_ENABLED && !UE_BUILD_SHIPPING
#define LOGTRACE_ENABLED 1
#else
#define LOGTRACE_ENABLED 0
#endif
#endif

#if LOGTRACE_ENABLED
#include "ProfilingDebugging/FormatArgsTrace.h"

#if !defined(LOGTRACE_RUNTIME_FORMATTING_ENABLED)
#define LOGTRACE_RUNTIME_FORMATTING_ENABLED 1
#endif

UE_TRACE_CHANNEL_EXTERN(LogChannel, CORE_API)

struct FLogCategoryBase;
namespace UE { namespace Trace { class FChannel; } }

struct FLogTrace
{
	/** Allocate a unique 64-bit identifier. */
	CORE_API static uint64 AllocateTraceId();

	CORE_API static void OutputLogCategory(const FLogCategoryBase* Category, const TCHAR* Name, ELogVerbosity::Type DefaultVerbosity);

	/** If LogPoint is zero, outputs the log message spec and assigns LogPoint. Always returns the non-zero LogPoint. */
	CORE_API static uint64 OutputLogMessageSpec(std::atomic<uint64>& LogPoint, const FLogCategoryBase* Category, ELogVerbosity::Type Verbosity, const ANSICHAR* File, int32 Line, const TCHAR* Format);

	/** Formats the message and sends it as a single argument. LogPoint must be a log message spec with a format of "%s". */
	CORE_API static void OutputLogMessageSimple(uint64 LogPoint, const TCHAR* Fmt, ...);

	template <typename... Types>
	FORCENOINLINE static void OutputLogMessage(uint64 LogPoint, Types... FormatArgs)
	{
		// This inline size covers 99.96% of log messages in sampled traces
		FFormatArgsTrace::TBufferWithOverflow<1600> Buffer;
		const int32 FormatArgsSize = FFormatArgsTrace::EncodeArgumentsWithArray(Buffer, FormatArgs...);
		const uint8* FormatArgsBuffer = Buffer.GetData();
		if (FormatArgsSize && FormatArgsSize < INT32_MAX)
		{
			OutputLogMessageInternal(LogPoint, FormatArgsSize, FormatArgsBuffer);
		}
	}

private:
	CORE_API static void OutputLogMessageInternal(uint64 LogPoint, int32 EncodedFormatArgsSize, const uint8* EncodedFormatArgs);
};

#define TRACE_LOG_CATEGORY(Category, Name, DefaultVerbosity) \
	FLogTrace::OutputLogCategory(Category, Name, DefaultVerbosity)

#if LOGTRACE_RUNTIME_FORMATTING_ENABLED
#define TRACE_LOG_MESSAGE(Category, Verbosity, Format, ...) \
	do \
	{ \
		if (UE_TRACE_CHANNELEXPR_IS_ENABLED(LogChannel)) \
		{ \
			static std::atomic<uint64> UE_JOIN(__LogPoint, __LINE__); \
			uint64 UE_JOIN(__LocalLogPoint, __LINE__) = UE_JOIN(__LogPoint, __LINE__).load(std::memory_order_relaxed); \
			if (UE_JOIN(__LocalLogPoint, __LINE__) == 0) \
			{ \
				UE_JOIN(__LocalLogPoint, __LINE__) = FLogTrace::OutputLogMessageSpec(UE_JOIN(__LogPoint, __LINE__), &Category, ELogVerbosity::Verbosity, __FILE__, __LINE__, TEXT("%s")); \
			} \
			FLogTrace::OutputLogMessageSimple(UE_JOIN(__LocalLogPoint, __LINE__), Format, ##__VA_ARGS__); \
		} \
	} \
	while (false)
#else
#define TRACE_LOG_MESSAGE(Category, Verbosity, Format, ...) \
	do \
	{ \
		static_assert(TIsArrayOrRefOfTypeByPredicate<decltype(Format), TIsCharEncodingCompatibleWithTCHAR>::Value, "Formatting string must be a TCHAR array."); \
		if (UE_TRACE_CHANNELEXPR_IS_ENABLED(LogChannel)) \
		{ \
			static std::atomic<uint64> UE_JOIN(__LogPoint, __LINE__); \
			uint64 UE_JOIN(__LocalLogPoint, __LINE__) = UE_JOIN(__LogPoint, __LINE__).load(std::memory_order_relaxed); \
			if (UE_JOIN(__LocalLogPoint, __LINE__) == 0) \
			{ \
				UE_JOIN(__LocalLogPoint, __LINE__) = FLogTrace::OutputLogMessageSpec(UE_JOIN(__LogPoint, __LINE__), &Category, ELogVerbosity::Verbosity, __FILE__, __LINE__, (const TCHAR*)Format); \
			} \
			FLogTrace::OutputLogMessage(UE_JOIN(__LocalLogPoint, __LINE__), ##__VA_ARGS__); \
		} \
	} \
	while (false)
#endif

#else
#define TRACE_LOG_CATEGORY(Category, Name, DefaultVerbosity)
#define TRACE_LOG_MESSAGE(Category, Verbosity, Format, ...)
#endif
