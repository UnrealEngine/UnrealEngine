// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Logging/LogTrace.h"

#if LOGTRACE_ENABLED

#include "HAL/PlatformTime.h"
#include "HAL/PlatformTLS.h"
#include "Logging/LogCategory.h"
#include "Misc/ScopeLock.h"
#include "Misc/VarArgs.h"
#include "Templates/Function.h"
#include "Trace/Trace.inl"

#include <atomic>

UE_TRACE_CHANNEL_DEFINE(LogChannel,
	"Captures engine UE_LOGF output (category, verbosity, file/line, formatted message); "
	"shown in the Log view in Unreal Insights.")

// The CategoryPointer and LogPoint fields below were pointers in the past and their names from that
// version have been retained for backward compatibility. They are now opaque 64-bit identifiers.

UE_TRACE_EVENT_BEGIN(Logging, LogCategory, NoSync|Important)
	UE_TRACE_EVENT_FIELD(uint64, CategoryPointer)
	UE_TRACE_EVENT_FIELD(uint8, DefaultVerbosity)
	UE_TRACE_EVENT_FIELD(UE::Trace::AnsiString, Name)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(Logging, LogMessageSpec, NoSync|Important)
	UE_TRACE_EVENT_FIELD(uint64, LogPoint)
	UE_TRACE_EVENT_FIELD(uint64, CategoryPointer)
	UE_TRACE_EVENT_FIELD(int32, Line)
	UE_TRACE_EVENT_FIELD(uint8, Verbosity)
	UE_TRACE_EVENT_FIELD(UE::Trace::AnsiString, FileName)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, FormatString)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(Logging, LogMessage, NoSync)
	UE_TRACE_EVENT_FIELD(uint64, LogPoint)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint8[], FormatArgs)
UE_TRACE_EVENT_END()

uint64 FLogTrace::AllocateTraceId()
{
	// Allocates a unique 64-bit identifier that is designed to avoid clashing with valid pointers.
	// Setting the top 16 bits avoids collision with a valid address which will never be in that range.
	// No check is done for wrapping because wrapping a 48-bit counter is infeasible when their range
	// is limited by the number of log categories constructed and the number of log statements executed
	// in the lifetime of the process.
	static constexpr uint64 LogTraceIdPrefix = uint64(0xffff) << 48;
	static constexpr uint64 LogTraceIdIndexMask = (uint64(1) << 48) - 1;
	static std::atomic<uint64> LogTraceIdCounter = 0;
	const uint64 Index = LogTraceIdCounter.fetch_add(1, std::memory_order_relaxed) + 1;
	return LogTraceIdPrefix | (Index & LogTraceIdIndexMask);
}

void FLogTrace::OutputLogCategory(const FLogCategoryBase* Category, const TCHAR* Name, ELogVerbosity::Type DefaultVerbosity)
{
	uint16 NameLen = uint16(FCString::Strlen(Name));
	UE_TRACE_LOG(Logging, LogCategory, LogChannel, NameLen * sizeof(ANSICHAR))
		<< LogCategory.CategoryPointer(Category->GetTraceId())
		<< LogCategory.DefaultVerbosity(DefaultVerbosity)
		<< LogCategory.Name(Name, NameLen);
}

uint64 FLogTrace::OutputLogMessageSpec(std::atomic<uint64>& LogPoint, const FLogCategoryBase* Category, ELogVerbosity::Type Verbosity, const ANSICHAR* File, int32 Line, const TCHAR* Format)
{
	uint64 LocalLogPoint = LogPoint.load(std::memory_order_relaxed);
	if (LocalLogPoint == 0)
	{
		const uint64 NewLogPoint = AllocateTraceId();
		if (LogPoint.compare_exchange_strong(LocalLogPoint, NewLogPoint, std::memory_order_relaxed))
		{
			// Another thread may trace a message using this log point before the message spec is traced.
			// Analysis resolves the preceding messages when it processes the message spec.
			LocalLogPoint = NewLogPoint;
			File = File ? File : "";
			uint16 FileNameLen = uint16(strlen(File));
			uint16 FormatStringLen = uint16(FCString::Strlen(Format));
			uint32 DataSize = (FileNameLen * sizeof(ANSICHAR)) + (FormatStringLen * sizeof(TCHAR));
			UE_TRACE_LOG(Logging, LogMessageSpec, LogChannel, DataSize)
				<< LogMessageSpec.LogPoint(LocalLogPoint)
				<< LogMessageSpec.CategoryPointer(Category->GetTraceId())
				<< LogMessageSpec.Line(Line)
				<< LogMessageSpec.Verbosity(Verbosity)
				<< LogMessageSpec.FileName(File, FileNameLen)
				<< LogMessageSpec.FormatString(Format, FormatStringLen);
		}
	}
	return LocalLogPoint;
}

void FLogTrace::OutputLogMessageInternal(uint64 LogPoint, int32 EncodedFormatArgsSize, const uint8* EncodedFormatArgs)
{
	UE_TRACE_LOG(Logging, LogMessage, LogChannel)
		<< LogMessage.LogPoint(LogPoint)
		<< LogMessage.Cycle(FPlatformTime::Cycles64())
		<< LogMessage.FormatArgs(EncodedFormatArgs, EncodedFormatArgsSize);
}

#if LOGTRACE_RUNTIME_FORMATTING_ENABLED
static FCriticalSection* GetLogTraceStaticBufferGuard()
{
	static FCriticalSection CS;
	return &CS;
}

static TCHAR LogTraceStaticBuffer[8192];

void FLogTrace::OutputLogMessageSimple(uint64 LogPoint, const TCHAR* Fmt, ...)
{
	FScopeLock MsgLock(GetLogTraceStaticBufferGuard());
	GET_TYPED_VARARGS(TCHAR, LogTraceStaticBuffer, UE_ARRAY_COUNT(LogTraceStaticBuffer), UE_ARRAY_COUNT(LogTraceStaticBuffer) - 1, Fmt, Fmt);
	FLogTrace::OutputLogMessage(LogPoint, LogTraceStaticBuffer);
}
#endif // LOGTRACE_RUNTIME_FORMATTING_ENABLED

#endif // LOGTRACE_ENABLED
