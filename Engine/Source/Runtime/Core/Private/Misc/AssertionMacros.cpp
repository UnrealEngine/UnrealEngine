// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AssertionMacros.h"
#include "Misc/VarArgs.h"
#include "HAL/UnrealMemory.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/Atomic.h"
#include "Misc/CString.h"
#include "Misc/Crc.h"
#include "Async/UniqueLock.h"
#include "Async/RecursiveWordMutex.h"
#include "AutoRTFM.h"
#include "Containers/UnrealString.h"
#include "Containers/StringConv.h"
#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformStackWalk.h"
#include "HAL/PlatformStackWalk.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "CoreGlobals.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeExit.h"
#include "Misc/CoreMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/OutputDeviceError.h"
#include "Misc/StringBuilder.h"
#include "Stats/StatsMisc.h"
#include "Misc/CoreDelegates.h"
#include "HAL/ExceptionHandling.h"
#include "HAL/ThreadHeartBeat.h"
#include "HAL/IConsoleManager.h"
#include "AutoRTFM.h"

// Stack walking can race with ASAN's usage of DbgHelp (which is not thread safe), so we're
// not going to report callstacks for failed ensures and checks if ASAN is enabled.
#if PLATFORM_WINDOWS && PLATFORM_HAS_ASAN_INCLUDE
#	if defined(__SANITIZE_ADDRESS__)
#		define ASSERT_DISABLE_BACKTRACE_DUE_TO_ASAN 1
#	elif defined(__has_feature)
#		if __has_feature(address_sanitizer)
#			define ASSERT_DISABLE_BACKTRACE_DUE_TO_ASAN 1
#		endif
#	endif
#endif

#ifndef ASSERT_DISABLE_BACKTRACE_DUE_TO_ASAN
#	define ASSERT_DISABLE_BACKTRACE_DUE_TO_ASAN 0
#endif


namespace
{
	// used to track state of assets/ensures
	bool bHasAsserted = false;
	TAtomic<SIZE_T> NumEnsureFailures {0};
	int32 ActiveEnsureCount = 0;

	// Lock used to synchronize the fail debug calls.
	// Using FWordMutex because it is zero-initialized and has no destructor.
	UE::FWordMutex FailDebugMutex;

	// Guarded by FailDebugMutex.
	uint32 ErrorHistWriteCount = 0;

	// Identifies the contents of the error buffers, so a writer can tell later whether another thread has changed them.
	// The lengths usually catch crash handlers, which write both buffers without taking FailDebugMutex.
	struct FErrorHistState
	{
		uint32 WriteCount = 0;
		int32 Length = 0;
		int32 DescriptionLength = 0;

		bool operator==(const FErrorHistState&) const = default;
	};

	// Requires FailDebugMutex.
	FErrorHistState GetErrorHistState()
	{
		return { ErrorHistWriteCount, FCString::Strlen(GErrorHist), FCString::Strlen(GErrorExceptionDescription) };
	}

	// State of the error buffers when the last FErrorHistWriter on this thread released FailDebugMutex.
	thread_local FErrorHistState ThreadLastErrorHistWrite;

	struct FTempCommandLineScope
	{
		// The code which is run when an assert or ensure fails (without a
		// debugger attached) calls FCommandLine::Get() *a lot*. If the failed
		// assert is before a command line has been set then the many Get()
		// calls will in turn throw asserts.  It is impractical to chase these
		// and guard against calling Get() and inappropriate in many instances.
		FTempCommandLineScope()
		{
			if (!FCommandLine::IsInitialized())
			{
				FCommandLine::Set(TEXT(""));
				bShouldReset = true;
			}
		}

		~FTempCommandLineScope()
		{
			if (bShouldReset)
			{
				FCommandLine::Reset();
			}
		}

		bool bShouldReset = false;
	};
}

#define FILE_LINE_DESC_ANSI " [File:%hs] [Line: %i] "

/*
	GErrorHist is the hand-off point shared by these flows:
	* Whatever detects the failure formats into GErrorHist via StaticFailDebug[V].
	* Whatever reports the failure hands GErrorHist to GError.

	Ensure behavior

	* ensure()/ensureAlways() call UE::Assert::Private::EnsureFailedOnce/Always -> EnsureFailedImpl
	* ensureMsgf()/ensureAlwaysMsgf() call UE::Assert::Private::CheckEnsureFailed to check whether to report,
	  then call UE::Assert::Private::EnsureFailed -> EnsureFailedV
	* Both gate on ShouldReportEnsure followed by ClaimEnsure, then call ReportEnsureFailed, which formats
	  the message and calls FDebug::EnsureFailed(), which:
		* Calls StaticFailDebugV to populate GErrorHist (without callstack)
		* Prints the script callstack (if any)
		* Logs the callstack and attempts to submit an error report
		* Clears GErrorHist and GErrorExceptionDescription on return. If it sent no report, it first checks that no other failure wrote to them
	* ReportEnsureFailed returns true only if a debugger is attached and breaking is enabled, both globally
	  (core.EnsureBreakEnabled) and for the calling thread (SetEnsureBreakEnabledForThread), and the macro
	  then executes PLATFORM_BREAK()
	* Execution continues as normal (on some platforms this can take ~30 secs to perform)

	Check behavior

	* check()/verify() and checkf()/verifyf() each wrap UE_CHECK_EX, differing only in which reporting
	  expression they hand it: UE::Assert::Private::DebuggableAssertFailed with or without a message.
	  Those capture PLATFORM_RETURN_ADDRESS() and forward to FDebug::DebuggableAssertFailedV
	* FDebug::DebuggableAssertFailedV first offers the failure to the thread_local handler from SetAssertHandler,
	  if any, and returns false to continue execution if the handler returns true
	* Otherwise FDebug::DebuggableAssertFailedV calls StaticFailDebugV, which populates GErrorHist with the
	  failure message and, where AllowsCallStackDumpDuringAssert(), the callstack
	* It then flushes the log and, if no debugger is attached, hands GErrorHist to GError via
	  FDebug::ProcessFatalError
	* If a debugger is attached it returns true instead, and UE_CHECK_EX executes PLATFORM_BREAK()
	* Once GError has been given the error, behavior depends on the platform-specific error output
	  device implementation
		* Desktop platforms (Windows, Mac, Linux) will generally throw an exception and in the handler attempt to submit a crash report and exit
		* Console platforms will generally dump the info to the log and abort()

	Fatal-error behavior

	* UE_LOGF/UE_LOGFMT with "Fatal" verbosity, UE::Logging::DynamicLog, UE::DispatchDynamicLogRecord,
	  eventually format the failure message and call StaticFailDebug[V], populating GErrorHist as above
	* FDebug::ProcessFatalError is then called, and from this point behavior is identical to an assert
	  but with a different message
	* Fatal logs terminate the process and never return

	FDebug::AssertFailed[V] reproduce the check flow for callers reporting their own assertions,
	but do not offer the caller a chance to break and ignore the assert handler: they always terminate.
*/

/** 
 * Use this CVar to control whether ensures count as errors or warnings. 
 * Errors will fail certain processes like cooks, whereas warnings will not.
 */
int32 GEnsuresAreErrors = 1;
FAutoConsoleVariableRef CVarEnsuresAreErrors(
	TEXT("core.EnsuresAreErrors"),
	GEnsuresAreErrors,
	TEXT("True means failed ensures are logged as errors. False means they are logged as warnings."),
	ECVF_Default);

bool GEnsureAlwaysEnabled = true;
FAutoConsoleVariableRef CVarEnsureAlwaysEnabled(
	TEXT("core.EnsureAlwaysEnabled"),
	GEnsureAlwaysEnabled,
	TEXT("Set to false to turn ensureAlways into regular ensure"),
	ECVF_Default);

bool GEnsureBreakEnabled = true;
FAutoConsoleVariableRef CVarEnsureBreakEnabled(
	TEXT("core.EnsureBreakEnabled"),
	GEnsureBreakEnabled,
	TEXT("Set to false to turn off the debugger catching ensures"),
	ECVF_Default);

static thread_local bool GThreadEnsureBreakEnabled = true;

bool UE::Assert::SetEnsureBreakEnabledForThread(bool bEnabled)
{
	const bool bWasEnabled = GThreadEnsureBreakEnabled;
	GThreadEnsureBreakEnabled = bEnabled;
	return bWasEnabled;
}

// Ensure serial number that is stamped onto each ensure when it is triggered.
// Do not set directly - use ResetEnsureState() to guarantee that we cannot wrap to 0 which
//     would cause all unexecuted ensures to appear as though they were already executed.
std::atomic<uint8> GEnsureSerial = 1;
void ResetEnsureState()
{
	uint8 Current = GEnsureSerial.load(std::memory_order_relaxed);
	for(;;)
	{
		// Ensure that we do not ever assign 0 (which would cause all ensures to appear to have already triggered)
		//     by wrapping at 255 first, then incrementing
		const uint8 New = (Current%255)+1;
		if (GEnsureSerial.compare_exchange_weak(Current, New, std::memory_order_relaxed))
		{
			break;
		}
	}
}
FAutoConsoleCommand CVarResetEnsureState(
	TEXT("core.ResetEnsureState"),
	TEXT("Reset all ensures so they will fire again"),
	FConsoleCommandDelegate::CreateStatic(ResetEnsureState)
	);

int32 GUserEnsureState = 1;
FAutoConsoleVariableRef CVarEnsureStateRef(
	TEXT("core.EnsureState"),
	GUserEnsureState,
	TEXT("Set the underlying value/counter for ensure, its initial value is 1. The value will be reinterpreted as unsigned and wrapped to 0-255. A value of 0 will cause all unexecuted ensures to appear to have already been executed."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InVariable){
		// We do allow the cvar to set this to 0 - this will have the effect of making all
		//   ensures appear to have already triggered, but the assumption is that a user
		//   invoking this cvar understands the implications.
		const uint8 Unsigned = static_cast<uint8>(static_cast<uint32>(GUserEnsureState) % 256);
		GEnsureSerial.store(Unsigned, std::memory_order_relaxed);
	})
);

CORE_API void (*GPrintScriptCallStackFn)() = nullptr;

void PrintScriptCallstack()
{
	if(GPrintScriptCallStackFn)
	{
		GPrintScriptCallStackFn();
	}
}

class AUTORTFM_DISABLE FErrorHistWriter
{
public:
	UE_NONCOPYABLE(FErrorHistWriter);

	inline FErrorHistWriter()
	{
		FailDebugMutex.Lock();
		++ErrorHistWriteCount;
	}

	inline ~FErrorHistWriter()
	{
		TerminateWith(TEXT(""));
		ThreadLastErrorHistWrite = GetErrorHistState();
		FailDebugMutex.Unlock();
	}

	inline void TerminateWith(const TCHAR* Text)
	{
		const int32 TextLen = FCString::Strlen(Text);
		if (Index + TextLen >= Capacity)
		{
			Index = Capacity - TextLen - 1;
		}
		Append(Text);
		GErrorHist[Index] = TCHAR(0);
	}

	void Append(const TCHAR* Text)
	{
		const int32 TextLen = FCString::Strlen(Text);
		const int32 CopyLen = FPlatformMath::Min(TextLen + 1, Capacity - Index);
		if (CopyLen > 1)
		{
			FCString::Strncpy(GErrorHist + Index, Text, CopyLen);
			Index += CopyLen - 1;
		}
	}

	template <typename CharType>
	void Append(const CharType* Text)
	{
		if (const int32 TextLen = TCString<CharType>::Strlen(Text))
		{
			const int32 RequiredLen = FPlatformString::ConvertedLength<TCHAR>(Text, TextLen);
			if (Index + RequiredLen < Capacity)
			{
				FPlatformString::Convert(GErrorHist + Index, RequiredLen, Text, TextLen);
				Index += RequiredLen;
			}
		}
	}

	void AppendV(const TCHAR* Format, va_list Args)
	{
		const int32 Len = FPlatformString::GetVarArgs(GErrorHist + Index, Capacity - Index, Format, Args);
		Index = FMath::Clamp(Index, Index + Len, Capacity - 1);
	}

	void AppendV(const UTF8CHAR* Format, va_list Args)
	{
		if (const int32 Len = TCString<UTF8CHAR>::GetVarArgs(Utf8Scratch, UE_ARRAY_COUNT(Utf8Scratch), Format, Args); Len > 0)
		{
			Append(Utf8Scratch);
		}
	}

	UE_REWRITE void AppendV(const ANSICHAR* Format, va_list Args)
	{
		AppendV((const UTF8CHAR*)Format, Args);
	}

	void Appendf(const TCHAR* Format, ...)
	{
		va_list Args;
		va_start(Args, Format);
		AppendV(Format, Args);
		va_end(Args);
	}

private:
	int32 Index = 0;

	static constexpr int32 Capacity = UE_ARRAY_COUNT(GErrorHist);

	// Scratch space for formatting as UTF-8.
	// This is static to avoid stack overflows.
	// This is safe to be static because its use is guarded by FailDebugMutex.
	inline static UTF8CHAR Utf8Scratch[Capacity] = {};
};

/**
 * Prints error to the debug output and copies the error into the global error message.
 */
template <UE::CCharType MessageCharType, UE::CCharType FormatCharType>
AUTORTFM_DISABLE FORCENOINLINE void StaticFailDebugV(
	const TCHAR* Error,
	const ANSICHAR* Expression,
	const ANSICHAR* File,
	int32 Line,
	bool bIsEnsure,
	void* ProgramCounter,
	const MessageCharType* Message,
	const FormatCharType* DescriptionFormat,
	va_list DescriptionArgs)
{
	PrintScriptCallstack();

	// some platforms (Windows, Mac, Linux) generate this themselves by throwing an exception and capturing
	// the backtrace later on
	ANSICHAR StackTrace[4096] = "";
	if (FPlatformProperties::AllowsCallStackDumpDuringAssert() && !bIsEnsure)
	{
#if ASSERT_DISABLE_BACKTRACE_DUE_TO_ASAN
		FCStringAnsi::Snprintf(StackTrace, UE_ARRAY_COUNT(StackTrace), "(callstack disabled due to ASAN)");
#else
		FPlatformStackWalk::StackWalkAndDump(StackTrace, UE_ARRAY_COUNT(StackTrace), ProgramCounter);
#endif
	}

	FErrorHistWriter Writer;
	Writer.Append(Error);
	Writer.Append(Expression);
	Writer.Appendf(TEXT(FILE_LINE_DESC_ANSI "\n"), File ? File : "Unknown", Line);
	if (Message)
	{
		Writer.Append(Message);
		Writer.TerminateWith(TEXT("\n"));
	}
	if (DescriptionFormat)
	{
		Writer.AppendV(DescriptionFormat, DescriptionArgs);
		Writer.TerminateWith(TEXT("\n"));
	}

	FPlatformMisc::LowLevelOutputDebugString(GErrorHist);

	if (*StackTrace)
	{
		Writer.Append(StackTrace);
		Writer.TerminateWith(TEXT("\n"));
	}

	Writer.TerminateWith(TEXT("\r\n\r\n"));

	if (GError)
	{
		GError->SetErrorProgramCounter(ProgramCounter);
	}
}

AUTORTFM_DISABLE FORCENOINLINE void VARARGS StaticFailDebug(const TCHAR* Error, const ANSICHAR* File, int32 Line, void* ProgramCounter, const UTF8CHAR* Message)
{
	va_list DescriptionArgs{};
	StaticFailDebugV(Error, /*Expression*/ "", File, Line, /*bIsEnsure*/ false, ProgramCounter, Message, /*DescriptionFormat*/ (const UTF8CHAR*)nullptr, DescriptionArgs);
}

AUTORTFM_DISABLE FORCENOINLINE void VARARGS StaticFailDebugV(const TCHAR* Error, const ANSICHAR* File, int32 Line, void* ProgramCounter, const UTF8CHAR* DescriptionFormat, va_list DescriptionArgs)
{
	StaticFailDebugV(Error, /*Expression*/ "", File, Line, /*bIsEnsure*/ false, ProgramCounter, /*Message*/ (const UTF8CHAR*)nullptr, DescriptionFormat, DescriptionArgs);
}

/// track thread asserts
bool FDebug::HasAsserted()
{
	return bHasAsserted;
}

// track ensures
bool FDebug::IsEnsuring()
{
	return ActiveEnsureCount > 0;
}
SIZE_T FDebug::GetNumEnsureFailures()
{
	return NumEnsureFailures.Load();
}

void FDebug::LogFormattedMessageWithCallstack(const FName& InLogName, const ANSICHAR* File, int32 Line, const TCHAR* Heading, const TCHAR* Message, ELogVerbosity::Type Verbosity)
{
	FLogCategoryName LogName(InLogName);

	const bool bLowLevel = LogName == NAME_None;
	const bool bWriteUATMarkers = FParse::Param(FCommandLine::Get(), TEXT("CrashForUAT")) && FParse::Param(FCommandLine::Get(), TEXT("stdout")) && !bLowLevel;

	if (bWriteUATMarkers)
	{
		UE::Logging::DynamicLog(File, Line, LogName, Verbosity, /*ProgramCounter*/ nullptr, "begin: stack for UAT");
	}

	if (bLowLevel)
	{
		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("%s\n"), Heading);
	}
	else
	{
		UE::Logging::DynamicLog(File, Line, LogName, Verbosity, /*ProgramCounter*/ nullptr, "%ls", Heading);
		UE::Logging::DynamicLog(File, Line, LogName, Verbosity, /*ProgramCounter*/ nullptr, "");
	}

	for (const TCHAR* LineStart = Message;; )
	{
		TCHAR SingleLine[1024];

		// Find the end of the current line
		const TCHAR* LineEnd = LineStart;
		TCHAR* SingleLineWritePos = SingleLine;
		int32 SpaceRemaining = UE_ARRAY_COUNT(SingleLine) - 1;

		while (SpaceRemaining > 0 && *LineEnd != 0 && *LineEnd != '\r' && *LineEnd != '\n')
		{
			*SingleLineWritePos++ = *LineEnd++;
			--SpaceRemaining;
		}

		// cap it
		*SingleLineWritePos = TEXT('\0');

		// prefix function lines with [Callstack] for parsing tools
		const TCHAR* Prefix = (FCString::Strnicmp(LineStart, TEXT("0x"), 2) == 0) ? TEXT("[Callstack] ") : TEXT("");

		// if this is an address line, prefix it with [Callstack]
		if (bLowLevel)
		{
			FPlatformMisc::LowLevelOutputDebugStringf(TEXT("%s%s\n"), Prefix, SingleLine);
		}
		else
		{
			UE::Logging::DynamicLog(File, Line, LogName, Verbosity, /*ProgramCounter*/ nullptr, "%ls%ls", Prefix, SingleLine);
		}
		
		// Quit if this was the last line
		if (*LineEnd == 0)
		{
			break;
		}

		// Move to the next line
		LineStart = (LineEnd[0] == '\r' && LineEnd[1] == '\n') ? (LineEnd + 2) : (LineEnd + 1);
	}

	if (bWriteUATMarkers)
	{
		UE::Logging::DynamicLog(File, Line, LogName, Verbosity, /*ProgramCounter*/ nullptr, "end: stack for UAT");
	}
}

#if DO_CHECK || DO_GUARD_SLOW || DO_ENSURE

thread_local TFunction<bool(const FEnsureHandlerArgs& Args)> EnsureHandler = nullptr;

TFunction<bool(const FEnsureHandlerArgs& Args)> SetEnsureHandler(TFunction<bool(const FEnsureHandlerArgs& Args)> Handler)
{
	TFunction<bool(const FEnsureHandlerArgs& Args)> OldHandler = EnsureHandler;
	EnsureHandler = MoveTemp(Handler);
	return OldHandler;
}

TFunction<bool(const FEnsureHandlerArgs& Args)> GetEnsureHandler()
{
	return EnsureHandler;
}

namespace UE::Assert
{

thread_local TUniqueFunction<bool(const FAssertHandlerArgs& Args)> AssertHandler = nullptr;

TUniqueFunction<bool(const FAssertHandlerArgs& Args)> SetAssertHandler(TUniqueFunction<bool(const FAssertHandlerArgs& Args)> Handler)
{
	TUniqueFunction<bool(const FAssertHandlerArgs& Args)> OldHandler = MoveTemp(AssertHandler);
	AssertHandler = MoveTemp(Handler);
	return OldHandler;
}

} // UE::Assert

static TAutoConsoleVariable<int32> CVarEnsureMaxReportsPerCallsite(
	TEXT("core.EnsureMaxReportsPerCallsite"),
	8,
	TEXT("Max crash-dump reports a single ensure callsite (file+line) generates per run. Default 8; set 0 for unlimited. Stops a runaway ensure from hanging the machine by repeatedly spawning CrashReportClient memory captures."),
	ECVF_Default);

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void FDebug::EnsureFailed(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* Msg)
{
	if (UNLIKELY(EnsureHandler && EnsureHandler({ Expr, Msg })))
	{
		return;
	}

	FTempCommandLineScope TempCommandLine;

	// if time isn't ready yet, we better not continue
	if (FPlatformTime::GetSecondsPerCycle() == 0.0)
	{
		return;
	}
	
	++NumEnsureFailures;

#if STATS
	FString EnsureFailedPerfMessage = FString::Printf(TEXT("FDebug::EnsureFailed"));
	SCOPE_LOG_TIME_IN_SECONDS(*EnsureFailedPerfMessage, nullptr)
#endif

	// You can set bShouldCrash to true to cause a regular assertion to trigger (stopping program execution) when an ensure() error occurs
	const bool bShouldCrash = false; // By default, don't crash on ensure()
	if (bShouldCrash)
	{
		FDebug::AssertFailed(Expr, File, Line, ProgramCounter, TEXT("%s"), Msg);
	}

	// Cap crash-dump reports per ensure callsite so a runaway ensure can't hang the box by re-capturing the same site thousands of times.
	if (const int32 MaxReportsPerSite = CVarEnsureMaxReportsPerCallsite.GetValueOnAnyThread(); MaxReportsPerSite > 0)
	{
		static UE::FWordMutex EnsureSiteCountLock;
		static TCompactMap<uint64, int32> EnsureSiteCounts;

		const uint64 SiteKey = ((uint64)FCrc::StrCrc32(File) << 32) | (uint32)Line;

		bool bHitCap = false;
		{
			UE::TUniqueLock Lock(EnsureSiteCountLock);
			int32& SiteCount = EnsureSiteCounts.FindOrAdd(SiteKey);

			if (SiteCount >= MaxReportsPerSite)
			{
				return;
			}

			bHitCap = (++SiteCount == MaxReportsPerSite);
		}

		if (bHitCap)
		{
			UE_LOGFMT(LogOutputDevice, Log, "Ensure at {File}:{Line} hit report cap {MaxReportsPerSite} (core.EnsureMaxReportsPerCallsite); suppressing further reports from this callsite.", File, Line, MaxReportsPerSite);
		}
	}

	// Should we spin here?
	FPlatformAtomics::InterlockedIncrement(&ActiveEnsureCount);
	ON_SCOPE_EXIT
	{
		FPlatformAtomics::InterlockedDecrement(&ActiveEnsureCount);
	};

	va_list DescriptionArgs{};
	StaticFailDebugV(TEXT("Ensure condition failed: "), Expr, File, Line, /*bIsEnsure*/ true, ProgramCounter, Msg, (const TCHAR*)nullptr, DescriptionArgs);
	FErrorHistState EnsureErrorHistState = ThreadLastErrorHistWrite;

	// Clear the ensure message on every exit path, otherwise a later crash logs it as the crash reason.
	// Leave both buffers alone if another thread has written its own error since, so that error is still logged.
	ON_SCOPE_EXIT
	{
		UE::TUniqueLock Lock(FailDebugMutex);
		if (GetErrorHistState() == EnsureErrorHistState)
		{
			GErrorHist[0] = TEXT('\0');
			GErrorExceptionDescription[0] = TEXT('\0');
		}
	};

	// Is there a debugger attached?  If not we'll submit an error report.
	if (FPlatformMisc::IsDebuggerPresent() && !GAlwaysReportCrash)
	{
		const FString CombinedErrorMsg = FString::Printf(TEXT("Ensure condition failed: %hs" FILE_LINE_DESC_ANSI "\n%s\n"), Expr, File, Line, Msg);
		FCoreDelegates::OnEnsureFailed.Broadcast(Expr, File, Line, Msg, *CombinedErrorMsg);

#if !NO_LOGGING
		if (GEnsuresAreErrors)
		{
			UE_LOGFMT(LogOutputDevice, Error, "{CombinedErrorMsg}", CombinedErrorMsg);
		}
		else
		{
			UE_LOGFMT(LogOutputDevice, Warning, "{CombinedErrorMsg}", CombinedErrorMsg);
		}
#endif
	}
	else
	{
		// If we determine that we have not sent a report for this ensure yet, send the report below.
		bool bShouldSendNewReport = false;

		// Create a final string that we'll output to the log (and error history buffer)
		TStringBuilder<1024> ErrorMsg;
		ErrorMsg.Appendf(TEXT("Ensure condition failed: %hs " FILE_LINE_DESC_ANSI LINE_TERMINATOR_ANSI "%s" LINE_TERMINATOR_ANSI "Stack: " LINE_TERMINATOR_ANSI), Expr, File, Line, Msg);

		// No debugger attached, so generate a call stack and submit a crash report
		// Walk the stack and dump it to the allocated memory.
		const SIZE_T StackTraceSize = 65535;
		ANSICHAR* StackTrace = (ANSICHAR*)FMemory::SystemMalloc(StackTraceSize);
		if (StackTrace != NULL)
		{
			// Stop checking heartbeat for this thread (and stop the gamethread hitch detector if we're the game thread).
			// Ensure can take a lot of time (when stackwalking), so we don't want hitches/hangs firing.
			// These are no-ops on threads that didn't already have a heartbeat etc.
			FSlowHeartBeatScope SuspendHeartBeat;
			FDisableHitchDetectorScope SuspendGameThreadHitch;

			{
#if STATS
				FString StackWalkPerfMessage = FString::Printf(TEXT("FPlatformStackWalk::StackWalkAndDump"));
				SCOPE_LOG_TIME_IN_SECONDS(*StackWalkPerfMessage, nullptr)
#endif
				StackTrace[0] = 0;
#if ASSERT_DISABLE_BACKTRACE_DUE_TO_ASAN
				FCStringAnsi::Snprintf(StackTrace, StackTraceSize, "(callstack disabled due to ASAN)");
#else
				FPlatformStackWalk::StackWalkAndDumpEx(StackTrace, StackTraceSize, ProgramCounter, FGenericPlatformStackWalk::EStackWalkFlags::FlagsUsedWhenHandlingEnsure);
#endif
			}

			// Also append the stack trace
			ErrorMsg.Append(StackTrace);
			FMemory::SystemFree(StackTrace);

			// Dump the error and flush the log.
#if !NO_LOGGING
			FDebug::LogFormattedMessageWithCallstack(LogOutputDevice.GetCategoryName(), __FILE__, __LINE__, TEXT("=== Handled ensure: ==="), *ErrorMsg, (GEnsuresAreErrors ? ELogVerbosity::Error : ELogVerbosity::Warning));
#endif
			GLog->Flush();

			FCoreDelegates::OnEnsureFailed.Broadcast(Expr, File, Line, Msg, *ErrorMsg);

			// Trace the error
#if !NO_LOGGING
			if (GEnsuresAreErrors)
			{
				TRACE_LOG_MESSAGE(LogOutputDevice, Error, TEXT("%s"), *ErrorMsg);
			}
			else
			{
				TRACE_LOG_MESSAGE(LogOutputDevice, Warning, TEXT("%s"), *ErrorMsg);
			}
#endif
			if (FParse::Param(FCommandLine::Get(), TEXT("nocrashreports")))
			{
				return;
			}

			// Submit the error report to the server! (and display a balloon in the system tray)
			if (GEnsuresAreErrors)
			{
				// How many unique previous errors we should keep track of
				const uint32 MaxPreviousErrorsToTrack = 4;
				static uint32 StaticPreviousErrorCount = 0;
				if (StaticPreviousErrorCount < MaxPreviousErrorsToTrack)
				{
					// Check to see if we've already reported this error.  No point in blasting the server with
					// the same error over and over again in a single application session.
					bool bHasErrorAlreadyBeenReported = false;

					// Static: Array of previous unique error message CRCs
					static uint32 StaticPreviousErrorCRCs[MaxPreviousErrorsToTrack];

					// Compute CRC of error string.  Note that along with the call stack, this includes the message
					// string passed to the macro, so only truly redundant errors will go unreported.  Though it also
					// means you shouldn't pass loop counters to ensureMsgf(), otherwise failures may spam the server!
					const uint32 ErrorStrCRC = FCrc::StrCrc_DEPRECATED(*ErrorMsg);

					for (uint32 CurErrorIndex = 0; CurErrorIndex < StaticPreviousErrorCount; ++CurErrorIndex)
					{
						if (StaticPreviousErrorCRCs[CurErrorIndex] == ErrorStrCRC)
						{
							// Found it!  This is a redundant error message.
							bHasErrorAlreadyBeenReported = true;
							break;
						}
					}

					// Add the element to the list and bump the count
					StaticPreviousErrorCRCs[StaticPreviousErrorCount++] = ErrorStrCRC;

					if (!bHasErrorAlreadyBeenReported)
					{
#if STATS
						FString SubmitErrorReporterfMessage = FString::Printf(TEXT("SubmitErrorReport"));
						SCOPE_LOG_TIME_IN_SECONDS(*SubmitErrorReporterfMessage, nullptr)
#endif

						FCoreDelegates::OnHandleSystemEnsure.Broadcast();

						FPlatformMisc::SubmitErrorReport(*ErrorMsg, EErrorReportMode::Balloon);

						bShouldSendNewReport = true;
					}
				}
			}
		}
		else
		{
			const FString CombinedErrorMsg = FString::Printf(TEXT("Ensure condition failed: %hs" FILE_LINE_DESC_ANSI "\n%s\n"), Expr, File, Line, Msg);
			FCoreDelegates::OnEnsureFailed.Broadcast(Expr, File, Line, Msg, *CombinedErrorMsg);

			if (FParse::Param(FCommandLine::Get(), TEXT("nocrashreports")))
			{
				return;
			}

			// If we fail to generate the string to identify the crash we don't know if we should skip sending the report,
			// so we will just send the report anyway.
			bShouldSendNewReport = !!GEnsuresAreErrors;

			// Add message to log even without stacktrace. It is useful for testing fail on ensure.
#if !NO_LOGGING
			if (GEnsuresAreErrors)
			{
				UE_LOGFMT(LogOutputDevice, Error, "Ensure condition failed: {Expr} [File:{File}] [Line: {Line}]", Expr, File, Line);
			}
			else
			{
				UE_LOGFMT(LogOutputDevice, Warning, "Ensure condition failed: {Expr} [File:{File}] [Line: {Line}]", Expr, File, Line);
			}
#endif
		}

		if (bShouldSendNewReport)
		{
#if STATS
			FString SendNewReportMessage = FString::Printf(TEXT("SendNewReport"));
			SCOPE_LOG_TIME_IN_SECONDS(*SendNewReportMessage, nullptr)
#endif

#if PLATFORM_USE_REPORT_ENSURE
			UE::TUniqueLock Lock(FailDebugMutex);
			ReportEnsure(*ErrorMsg, ProgramCounter);

			GErrorHist[0] = TEXT('\0');
			GErrorExceptionDescription[0] = TEXT('\0');
#endif
		}
	}
}

AUTORTFM_OPEN
UE_COLD UE_MINSIZE UE_DEBUG_SECTION
bool UE::Assert::Private::DebuggableAssertFailed(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line)
{
	return FDebug::DebuggableAssertFailed(Expr, File, Line, PLATFORM_RETURN_ADDRESS(), TEXT(""));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
bool UE::Assert::Private::DebuggableAssertFailed(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, const TCHAR* Format, ...)
{
	va_list Args;
	va_start(Args, Format);
	const bool bBreak = FDebug::DebuggableAssertFailedV(Expr, File, Line, PLATFORM_RETURN_ADDRESS(), Format, Args);
	va_end(Args);
	return bBreak;
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
bool FDebug::DebuggableAssertFailed(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* Format, ...)
{
	va_list Args;
	va_start(Args, Format);
	const bool bBreak = DebuggableAssertFailedV(Expr, File, Line, ProgramCounter, Format, Args);
	va_end(Args);
	return bBreak;
}

AUTORTFM_OPEN
UE_COLD UE_MINSIZE UE_DEBUG_SECTION
bool FDebug::DebuggableAssertFailedV(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* Format, va_list Args)
{
	if (UNLIKELY(UE::Assert::AssertHandler))
	{
		TStringBuilder<1024> Message;
		va_list HandlerArgs;
		va_copy(HandlerArgs, Args);
		Message.AppendV(Format, HandlerArgs);
		va_end(HandlerArgs);
		if (UE::Assert::AssertHandler({Expr, File, Line, *Message}))
		{
			return false;
		}
	}

	// Ignore this assert if we're already forcibly shutting down because of a critical error.
	if (!GIsCriticalError)
	{
		StaticFailDebugV(TEXT("Assertion failed: "), Expr, File, Line, /*bIsEnsure*/ false, ProgramCounter, /*Message*/ (const UTF8CHAR*)nullptr, Format, Args);
	}

	if (GLog)
	{
		// Flushing the logs here increases the likelihood that recent messages will be written to the log file, stdout, and the debugger console.
		// Without this, recent messages may not be reported when debugger stops due to an assertion failure.
		GLog->Flush();
	}

	if (!FPlatformMisc::IsDebuggerPresent())
	{
		FPlatformMisc::PromptForRemoteDebugging(false);
		FDebug::ProcessFatalError(ProgramCounter);
	}

	return UE_IF(UE_BUILD_SHIPPING, true, !GIgnoreDebugger);
}

#endif // DO_CHECK || DO_GUARD_SLOW || DO_ENSURE

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void FDebug::AssertFailedV(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* Format, va_list Args)
{
	StaticFailDebugV(TEXT("Assertion failed: "), Expr, File, Line, /*bIsEnsure*/ false, ProgramCounter, /*Message*/ (const UTF8CHAR*)nullptr, Format, Args);

	UE_DEBUG_BREAK_AND_PROMPT_FOR_REMOTE();
	FDebug::ProcessFatalError(ProgramCounter);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void VARARGS FDebug::AssertFailed(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* Format, ...)
{
	va_list Args;
	va_start(Args, Format);
	AssertFailedV(Expr, File, Line, ProgramCounter, Format, Args);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void FDebug::ProcessFatalError(void* ProgramCounter)
{
	FTempCommandLineScope TempCommandLine;

	// This is not perfect because another thread might crash and be handled before this assert
	// but this static variable will report the crash as an assert. Given complexity of a thread
	// aware solution, this should be good enough. If crash reports are obviously wrong we can
	// look into fixing this.
	bHasAsserted = true;

	if (GError)
	{
		GError->SetErrorProgramCounter(ProgramCounter);
		GError->Logf(TEXT("%s"), GErrorHist);
	}
	else
	{
		GIsCriticalError = 1;
		FPlatformMisc::LowLevelOutputDebugString(GErrorHist);
	}

	FPlatformMisc::RequestExit(/*bForce*/ true, TEXT("FDebug::ProcessFatalError"));
	for (;;);
}

template <UE::CCharType FormatCharType>
AUTORTFM_OPEN UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static void LowLevelFatalErrorFailDebugV(const ANSICHAR* File, int32 Line, void* ProgramCounter, const FormatCharType* Format, va_list Args)
{
	StaticFailDebugV(TEXT("LowLevelFatalError"), /*Expression*/ "", File, Line, /*bIsEnsure*/ false, ProgramCounter, /*Message*/ (const UTF8CHAR*)nullptr, Format, Args);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void VARARGS UE::Assert::Private::ProcessLowLevelFatalError(const ANSICHAR* File, int32 Line, const TCHAR* Format, ...)
{
	va_list Args;
	va_start(Args, Format);
	LowLevelFatalErrorFailDebugV(File, Line, PLATFORM_RETURN_ADDRESS(), Format, Args);
	va_end(Args);

	UE_DEBUG_BREAK_AND_PROMPT_FOR_REMOTE();
	FDebug::ProcessFatalError(PLATFORM_RETURN_ADDRESS());
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void VARARGS UE::Assert::Private::ProcessLowLevelFatalError(const ANSICHAR* File, int32 Line, const ANSICHAR* Format, ...)
{
	va_list Args;
	va_start(Args, Format);
	LowLevelFatalErrorFailDebugV(File, Line, PLATFORM_RETURN_ADDRESS(), (const UTF8CHAR*)Format, Args);
	va_end(Args);

	UE_DEBUG_BREAK_AND_PROMPT_FOR_REMOTE();
	FDebug::ProcessFatalError(PLATFORM_RETURN_ADDRESS());
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void VARARGS UE::Assert::Private::ProcessLowLevelFatalError(const ANSICHAR* File, int32 Line, const UTF8CHAR* Format, ...)
{
	va_list Args;
	va_start(Args, Format);
	LowLevelFatalErrorFailDebugV(File, Line, PLATFORM_RETURN_ADDRESS(), Format, Args);
	va_end(Args);

	UE_DEBUG_BREAK_AND_PROMPT_FOR_REMOTE();
	FDebug::ProcessFatalError(PLATFORM_RETURN_ADDRESS());
}

void FDebug::DumpStackTraceToLog(const ELogVerbosity::Type LogVerbosity)
{
	DumpStackTraceToLog(TEXT("=== FDebug::DumpStackTrace(): ==="), LogVerbosity);
}

FORCENOINLINE void FDebug::DumpStackTraceToLog(const TCHAR* Heading, const ELogVerbosity::Type LogVerbosity)
{
#if !NO_LOGGING
	// Walk the stack and dump it to the allocated memory.
	const SIZE_T StackTraceSize = 65535;
	ANSICHAR* StackTrace = (ANSICHAR*)FMemory::SystemMalloc(StackTraceSize);

	{
#if STATS
		FString StackWalkPerfMessage = FString::Printf(TEXT("FPlatformStackWalk::StackWalkAndDump"));
		SCOPE_LOG_TIME_IN_SECONDS(*StackWalkPerfMessage, nullptr)
#endif
		StackTrace[0] = 0;

#if ASSERT_DISABLE_BACKTRACE_DUE_TO_ASAN
		FCStringAnsi::Snprintf(StackTrace, StackTraceSize, "(callstack disabled due to ASAN)");
#else
		const int32 NumStackFramesToIgnore = 1;
		FPlatformStackWalk::StackWalkAndDumpEx(StackTrace, StackTraceSize, NumStackFramesToIgnore, FGenericPlatformStackWalk::EStackWalkFlags::FlagsUsedWhenHandlingEnsure);
#endif
	}

	// Dump the error and flush the log.
	// ELogVerbosity::Error to make sure it gets printed in log for conveniency.
	FDebug::LogFormattedMessageWithCallstack(LogOutputDevice.GetCategoryName(), __FILE__, __LINE__, Heading, ANSI_TO_TCHAR(StackTrace), LogVerbosity);
	GLog->Flush();
	FMemory::SystemFree(StackTrace);
#endif
}

#if DO_ENSURE && !USING_CODE_ANALYSIS
namespace UE::Assert::Private
{
	static const int32 FormatBufferSize = 65535;
	static TCHAR FormatBuffer[FormatBufferSize];
	static FWordMutex FormatMutex;
}

static bool ShouldReportEnsure(bool bAlways, const std::atomic<uint8>& bExecuted)
{
	const uint8 EnsureSerial = GEnsureSerial.load(std::memory_order_relaxed);
	return ((bAlways && GEnsureAlwaysEnabled) || bExecuted.load(std::memory_order_relaxed) != EnsureSerial)
		&& FPlatformMisc::IsEnsureAllowed();
}

static bool ClaimEnsure(bool bAlways, std::atomic<uint8>& bExecuted)
{
	const uint8 EnsureSerial = GEnsureSerial.load(std::memory_order_relaxed);
	return bExecuted.exchange(EnsureSerial, std::memory_order_release) != EnsureSerial || (bAlways && GEnsureAlwaysEnabled);
}

AUTORTFM_OPEN
UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static bool ReportEnsureFailed(const ANSICHAR* Expr, const ANSICHAR* File, int32 Line, void* ProgramCounter, const TCHAR* Format, va_list Args)
{
	{
		UE::TUniqueLock Lock(UE::Assert::Private::FormatMutex);
		FCString::GetVarArgs(UE::Assert::Private::FormatBuffer, UE::Assert::Private::FormatBufferSize, Format, Args);
		FDebug::EnsureFailed(Expr, File, Line, ProgramCounter, UE::Assert::Private::FormatBuffer);
	}

	if (!FPlatformMisc::IsDebuggerPresent())
	{
		FPlatformMisc::PromptForRemoteDebugging(true);
		return false;
	}

#if UE_BUILD_SHIPPING
	return GEnsureBreakEnabled && GThreadEnsureBreakEnabled;
#else
	return GEnsureBreakEnabled && GThreadEnsureBreakEnabled && !GIgnoreDebugger;
#endif
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static bool EnsureFailedImpl(bool bAlways, std::atomic<uint8>& bExecuted, const ANSICHAR* File, int32 Line, const ANSICHAR* Expr, void* ProgramCounter)
{
	va_list Args{};
	return ShouldReportEnsure(bAlways, bExecuted)
		&& ClaimEnsure(bAlways, bExecuted)
		&& ReportEnsureFailed(Expr, File, Line, ProgramCounter, TEXT(""), Args);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
bool UE::Assert::Private::EnsureFailedOnce(std::atomic<uint8>& bExecuted, const ANSICHAR* File, int32 Line, const ANSICHAR* Expr)
{
	return EnsureFailedImpl(/*bAlways*/ false, bExecuted, File, Line, Expr, PLATFORM_RETURN_ADDRESS());
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
bool UE::Assert::Private::EnsureFailedAlways(std::atomic<uint8>& bExecuted, const ANSICHAR* File, int32 Line, const ANSICHAR* Expr)
{
	return EnsureFailedImpl(/*bAlways*/ true, bExecuted, File, Line, Expr, PLATFORM_RETURN_ADDRESS());
}

// Check done separately so we don't evaluate the var args if we're not expecting to process the ensure
UE_COLD UE_MINSIZE UE_DEBUG_SECTION
bool UE::Assert::Private::CheckEnsureFailed(const FStaticEnsureRecord* Ensure)
{
	return ShouldReportEnsure(Ensure->bAlways, Ensure->bExecuted);
}

AUTORTFM_OPEN
UE_COLD UE_MINSIZE UE_DEBUG_SECTION
static bool EnsureFailedV(const UE::Assert::Private::FStaticEnsureRecord* Ensure, void* ProgramCounter, va_list Args)
{
	return ClaimEnsure(Ensure->bAlways, Ensure->bExecuted)
		&& ReportEnsureFailed(Ensure->Expression, Ensure->File, Ensure->Line, ProgramCounter, Ensure->Format, Args);
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
bool VARARGS UE::Assert::Private::EnsureFailed(const FStaticEnsureRecord* Ensure, ...)
{
	va_list Args;
	va_start(Args, Ensure);
	const bool bResult = EnsureFailedV(Ensure, PLATFORM_RETURN_ADDRESS(), Args);
	va_end(Args);

	return bResult;
}
#endif

#undef FILE_LINE_DESC_ANSI
